#include "adminwindow.h"
#include "diagram.h"

#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QCompleter>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QEvent>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTime>
#include <QTimeEdit>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

bool pickTime(QWidget *parent, const QString &title, int hour, int minute,
              QTime &out)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QTimeEdit *edit = new QTimeEdit(QTime(hour, minute));
    edit->setDisplayFormat("HH:mm");
    layout->addWidget(new QLabel(title, &dialog));
    layout->addWidget(edit);
    QDialogButtonBox *box = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(box, &QDialogButtonBox::accepted, &dialog,
                     &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    layout->addWidget(box);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    out = edit->time();
    return true;
}

QString timeString(const QTime &t)
{
    return t.toString("HH:mm");
}

QTableWidget *makeTable(QWidget *parent,
                        const QStringList &headers)
{
    QTableWidget *table = new QTableWidget(parent);
    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setStretchLastSection(true);
    table->setAlternatingRowColors(true);
    return table;
}

bool trainHasFormation(const RailsysState *state, const char *trainId)
{
    Group *g = group_find((Group *)state->groups, state->group_count,
                          trainId);

    return g != nullptr && g->head != nullptr;
}

// 路线详情对话框
class RouteDialog : public QDialog
{
public:
    RouteDialog(QWidget *parent, const RailsysState *state,
                const Train *train)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("路线详情 - %1").arg(qs(train->id)));
        resize(620, 460);
        QVBoxLayout *layout = new QVBoxLayout(this);
        QLabel *head = new QLabel(
            QStringLiteral("%1  %2 → %3    %4 → %5    经停 %6 站")
                .arg(qs(train->id), qs(train->from), qs(train->to),
                     qs(train->depart), qs(train->arrive))
                .arg(train->stop_count),
            this);
        head->setObjectName(QStringLiteral("sectionTitle"));
        layout->addWidget(head);
        QTableWidget *table = makeTable(
            this, {"序号", "车站", "到达", "发车", "等级"});
        table->setRowCount(train->stop_count);
        for (int i = 0; i < train->stop_count; ++i) {
            table->setItem(i, 0, readOnlyItem(QString::number(i + 1)));
            table->setItem(i, 1, readOnlyItem(qs(train->stop_station[i])));
            table->setItem(i, 2, readOnlyItem(qs(train->stop_arrive[i])));
            table->setItem(i, 3, readOnlyItem(qs(train->stop_depart[i])));
            table->setItem(i, 4, readOnlyItem(
                stationGrade(state, train->stop_station[i])));
        }
        table->resizeColumnsToContents();
        layout->addWidget(table);
        if (train->stop_count == 0) {
            layout->addWidget(new QLabel(
                QStringLiteral("该车次暂无经停路线数据"), this));
        }
        QDialogButtonBox *box = new QDialogButtonBox(
            QDialogButtonBox::Close, this);
        connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
        layout->addWidget(box);
    }
};

// 座席图对话框
class SeatDialog : public QDialog
{
public:
    SeatDialog(QWidget *parent, RailsysState *state,
               const QString &trainId, const QString &coachId)
        : QDialog(parent), state(state), trainId(trainId),
          coachId(coachId)
    {
        setWindowTitle(QStringLiteral("座席图 - %1 / %2")
                           .arg(trainId, coachId));
        resize(880, 640);
        QVBoxLayout *layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        layout->setSpacing(10);
        infoLabel = new QLabel(this);
        infoLabel->setObjectName(QStringLiteral("sectionTitle"));
        layout->addWidget(infoLabel);
        QHBoxLayout *legend = new QHBoxLayout();
        QLabel *legendUsed = new QLabel(
            QStringLiteral("已占用 · 点击查看乘客"), this);
        legendUsed->setStyleSheet(
            "background:#e5e7eb;color:#475569;border-radius:10px;"
            "padding:4px 12px;font-size:12px;");
        QLabel *legendFree = new QLabel(
            QStringLiteral("空闲 · 点击分配座席"), this);
        legendFree->setStyleSheet(
            "background:#dcfce7;color:#166534;border-radius:10px;"
            "padding:4px 12px;font-size:12px;");
        legend->addWidget(legendUsed);
        legend->addWidget(legendFree);
        legend->addStretch();
        layout->addLayout(legend);
        QScrollArea *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        gridHost = new QWidget(scroll);
        gridLayout = new QGridLayout(gridHost);
        gridLayout->setHorizontalSpacing(8);
        gridLayout->setVerticalSpacing(8);
        gridLayout->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
        scroll->setWidget(gridHost);
        layout->addWidget(scroll, 1);
        QDialogButtonBox *box = new QDialogButtonBox(
            QDialogButtonBox::Close, this);
        connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(box);
        rebuild();
    }

private:
    RailsysState *state;
    QString trainId;
    QString coachId;
    QLabel *infoLabel;
    QWidget *gridHost;
    QGridLayout *gridLayout;

    void rebuild()
    {
        while (QLayoutItem *item = gridLayout->takeAt(0)) {
            if (item->widget() != nullptr) {
                delete item->widget();
            }
            delete item;
        }
        Group *group = group_find(state->groups, state->group_count,
                                  trainId.toUtf8().constData());
        Coach *coach = group != nullptr
                           ? group_find_coach(group,
                                              coachId.toUtf8().constData())
                           : nullptr;
        if (coach == nullptr) {
            infoLabel->setText(QStringLiteral("车厢不存在"));
            return;
        }
        const CoachType *type = coach_type_find(&state->coach_types,
                                                coach->type_id);
        int used = 0;
        for (int i = 0; i < coach->seats.capacity; ++i) {
            if (coach->seats.slots[i].used != 0) {
                ++used;
            }
        }
        infoLabel->setText(
            QStringLiteral("%1  ·  %2  ·  %3    座位 %4    已占 %5    空闲 %6")
                .arg(trainId, qs(coach->id),
                     qs(type != nullptr ? type->name : coach->type_id))
                .arg(coach->seats.capacity)
                .arg(used)
                .arg(coach->seats.capacity - used));
        int columns = coach->seats.columns > 0 ? coach->seats.columns : 5;
        int rows = coach->seats.rows > 0 ? coach->seats.rows : 1;
        int aisle = type != nullptr ? type->aisle_after : columns;
        int separator = type != nullptr ? type->row_separator : 0;
        gridLayout->setColumnMinimumWidth(0, 34);
        gridLayout->setColumnMinimumWidth(aisle + 2, 26);
        int gridRow = 0;
        int slot = 0;
        for (int r = 1; r <= rows; ++r) {
            QLabel *rowLabel = new QLabel(
                QStringLiteral("%1排").arg(r), gridHost);
            rowLabel->setStyleSheet(
                "color:#94a3b8;font-size:11px;font-weight:600;");
            rowLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            gridLayout->addWidget(rowLabel, gridRow, 0);
            for (int c = 0; c < columns; ++c) {
                int col = 1 + c + (c >= aisle ? 1 : 0);
                if (slot >= coach->seats.capacity) {
                    break;
                }
                const char *seatId = coach->seats.slots[slot].id;
                bool isUsed = coach->seats.slots[slot].used != 0;
                QPushButton *button = new QPushButton(qs(seatId), gridHost);
                button->setFixedSize(74, 36);
                button->setCursor(isUsed ? Qt::PointingHandCursor
                                         : Qt::PointingHandCursor);
                button->setStyleSheet(
                    isUsed
                        ? "QPushButton{background:#e5e7eb;color:#64748b;"
                          "border:1px solid #d5dbe3;border-radius:7px;"
                          "font-weight:700;}"
                          "QPushButton:hover{background:#dbe3ee;}"
                        : "QPushButton{background:#dcfce7;color:#166534;"
                          "border:1px solid #4ade80;border-radius:7px;"
                          "font-weight:700;}"
                          "QPushButton:hover{background:#bbf7d0;"
                          "border-color:#22c55e;}");
                QString sid = qs(seatId);
                if (isUsed) {
                    QStringList names;

                    for (int pi = 0; pi < state->passengers.length; ++pi) {
                        const Passenger *pax = &state->passengers.data[pi];

                        if (strcmp(pax->train_id,
                                   trainId.toUtf8().constData()) == 0 &&
                            strcmp(pax->coach_id,
                                   coachId.toUtf8().constData()) == 0 &&
                            strcmp(pax->seat_id, seatId) == 0) {
                            names << QStringLiteral("%1（%2→%3）")
                                         .arg(qs(pax->name),
                                              qs(pax->board),
                                              qs(pax->alight));
                        }
                    }
                    button->setToolTip(names.isEmpty()
                                           ? QStringLiteral("已占用，点击查看")
                                           : QStringLiteral("乘客：%1")
                                                 .arg(names.join(
                                                     QStringLiteral("、"))));
                }
                connect(button, &QPushButton::clicked, this,
                        [this, sid, isUsed]() {
                            if (isUsed) {
                                showSeatPassengers(sid);
                                QTimer::singleShot(
                                    0, this, [this]() { rebuild(); });
                            } else {
                                toggleSeat(sid);
                                QTimer::singleShot(
                                    0, this, [this]() { rebuild(); });
                            }
                        });
                gridLayout->addWidget(button, gridRow, col);
                ++slot;
            }
            ++gridRow;
            if (separator > 0 && r % separator == 0 && r < rows) {
                QLabel *sep = new QLabel(
                    QStringLiteral("· · · · · · · · · · · · · · · ·"),
                    gridHost);
                sep->setAlignment(Qt::AlignCenter);
                sep->setStyleSheet("color:#cbd5e1;");
                gridLayout->addWidget(sep, gridRow, 0, 1,
                                      columns + 2);
                ++gridRow;
            }
        }
    }

    void showSeatPassengers(const QString &seatId)
    {
        Group *group = group_find(state->groups, state->group_count,
                                  trainId.toUtf8().constData());
        Coach *coach = group != nullptr
                           ? group_find_coach(group,
                                              coachId.toUtf8().constData())
                           : nullptr;
        const CoachType *type =
            coach != nullptr
                ? coach_type_find(&state->coach_types, coach->type_id)
                : nullptr;
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("乘客信息 - %1 / %2 / %3")
                                  .arg(trainId, coachId, seatId));
        dialog.resize(760, 420);
        QVBoxLayout *layout = new QVBoxLayout(&dialog);
        QLabel *head = new QLabel(
            QStringLiteral("车次 %1   车厢 %2（%3）   座位 %4")
                .arg(trainId, coachId,
                     qs(type != nullptr ? type->name
                                        : (coach != nullptr
                                               ? coach->type_id
                                               : "")),
                     seatId),
            &dialog);
        head->setObjectName(QStringLiteral("sectionTitle"));
        layout->addWidget(head);
        QTableWidget *table = makeTable(
            &dialog, {"姓名", "身份证号码", "手机号码", "电子邮箱",
                      "上车站", "下车站"});
        std::vector<int> rows;
        for (int i = 0; i < state->passengers.length; ++i) {
            const Passenger *p = &state->passengers.data[i];

            if (strcmp(p->train_id, trainId.toUtf8().constData()) == 0 &&
                strcmp(p->coach_id, coachId.toUtf8().constData()) == 0 &&
                strcmp(p->seat_id, seatId.toUtf8().constData()) == 0) {
                rows.push_back(i);
            }
        }
        table->setRowCount(rows.size());
        for (int r = 0; r < (int)rows.size(); ++r) {
            const Passenger *p = &state->passengers.data[rows[r]];

            table->setItem(r, 0, readOnlyItem(qs(p->name)));
            table->setItem(r, 1, readOnlyItem(qs(p->id_number)));
            table->setItem(r, 2, readOnlyItem(qs(p->phone)));
            table->setItem(r, 3, readOnlyItem(qs(p->email)));
            table->setItem(r, 4, readOnlyItem(qs(p->board)));
            table->setItem(r, 5, readOnlyItem(qs(p->alight)));
        }
        table->resizeColumnsToContents();
        layout->addWidget(table, 1);
        if (rows.empty()) {
            layout->addWidget(new QLabel(
                QStringLiteral("未找到该座位的乘客记录"), &dialog));
        }
        QHBoxLayout *buttons = new QHBoxLayout();
        QPushButton *releaseBtn = new QPushButton(
            QStringLiteral("释放该座席"), &dialog);
        releaseBtn->setObjectName(QStringLiteral("danger"));
        QPushButton *closeBtn = new QPushButton(
            QStringLiteral("关闭"), &dialog);
        buttons->addWidget(releaseBtn);
        buttons->addStretch();
        buttons->addWidget(closeBtn);
        layout->addLayout(buttons);
        bool released = false;
        connect(releaseBtn, &QPushButton::clicked, &dialog, [&]() {
            if (!date_can_edit(state->current_date, state->today)) {
                QMessageBox::warning(
                    &dialog, QStringLiteral("只读日期"),
                    QStringLiteral("该日期只读，不能释放座席。"));
                return;
            }
            RailsysError error;

            if (service_seat_free(state,
                                  trainId.toUtf8().constData(),
                                  coachId.toUtf8().constData(),
                                  seatId.toUtf8().constData(),
                                  &error) != 0) {
                QMessageBox::warning(&dialog, QStringLiteral("释放失败"),
                                     qs(error.message));
                return;
            }
            released = true;
            dialog.accept();
        });
        connect(closeBtn, &QPushButton::clicked, &dialog,
                &QDialog::reject);
        dialog.exec();
        Q_UNUSED(released);
    }

    void toggleSeat(const QString &seatId)
    {
        RailsysError error;
        if (!date_can_edit(state->current_date, state->today)) {
            QMessageBox::warning(this, QStringLiteral("只读日期"),
                                 QStringLiteral("该日期只读，不能分配或释放座席。"));
            return;
        }
        Group *group = group_find(state->groups, state->group_count,
                                  trainId.toUtf8().constData());
        Coach *coach = group != nullptr
                           ? group_find_coach(group,
                                              coachId.toUtf8().constData())
                           : nullptr;
        if (coach == nullptr) {
            return;
        }
        bool used = false;
        for (int i = 0; i < coach->seats.capacity; ++i) {
            if (strcmp(coach->seats.slots[i].id,
                       seatId.toUtf8().constData()) == 0 &&
                coach->seats.slots[i].used != 0) {
                used = true;
                break;
            }
        }
        int rc;
        if (used) {
            rc = service_seat_free(state,
                                   trainId.toUtf8().constData(),
                                   coachId.toUtf8().constData(),
                                   seatId.toUtf8().constData(), &error);
        } else {
            rc = service_seat_alloc_selected(
                state, trainId.toUtf8().constData(),
                coachId.toUtf8().constData(),
                seatId.toUtf8().constData(), &error);
        }
        if (rc != 0) {
            QMessageBox::warning(this, QStringLiteral("操作失败"),
                                 qs(error.message));
        }
    }
};


// 创建列车模板对话框
class CreateTemplateDialog : public QDialog
{
public:
    CreateTemplateDialog(QWidget *parent, const RailsysState *state)
        : QDialog(parent), state(state)
    {
        setWindowTitle(QStringLiteral("创建列车"));
        resize(520, 560);
        QVBoxLayout *layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        layout->setSpacing(10);

        QLabel *head = new QLabel(QStringLiteral("创建列车"), this);
        head->setObjectName(QStringLiteral("sectionTitle"));
        layout->addWidget(head);

        QFormLayout *idForm = new QFormLayout();
        idEdit = new QLineEdit(this);
        idEdit->setPlaceholderText(
            QStringLiteral("例如 G9501 / D9502 / C9503 / K9504"));
        idForm->addRow(QStringLiteral("列车编号 *"), idEdit);
        layout->addLayout(idForm);

        QHBoxLayout *filterRow = new QHBoxLayout();
        stationFilter = new QLineEdit(this);
        stationFilter->setClearButtonEnabled(true);
        stationFilter->setPlaceholderText(
            QStringLiteral("输入站名或城市筛选，例如 杭州 / 北京南"));
        filterRow->addWidget(new QLabel(QStringLiteral("当前站 *"), this));
        filterRow->addWidget(stationFilter, 1);
        layout->addLayout(filterRow);

        stationList = new QListWidget(this);
        stationList->setSelectionMode(QAbstractItemView::SingleSelection);
        stationList->setMinimumHeight(230);
        layout->addWidget(stationList, 1);

        stationSelectedLabel = new QLabel(
            QStringLiteral("已选当前站：未选择"), this);
        stationSelectedLabel->setObjectName(QStringLiteral("routeBox"));
        layout->addWidget(stationSelectedLabel);

        QLabel *tip = new QLabel(
            QStringLiteral("编号以 G/D/C/K 开头，分别自动套用编组 "
                           "dg8 / dg16 / c8 / k18；创建后可为列车选择路线发车。"),
            this);
        tip->setObjectName(QStringLiteral("muted"));
        tip->setWordWrap(true);
        layout->addWidget(tip);
        errorLabel = new QLabel(this);
        errorLabel->setObjectName(QStringLiteral("errorText"));
        layout->addWidget(errorLabel);
        QDialogButtonBox *box = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        connect(box, &QDialogButtonBox::accepted, this,
                [this]() { submit(); });
        connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(box);

        for (int i = 0; i < state->stations.length; ++i) {
            order.push_back(i);
        }
        std::stable_sort(order.begin(), order.end(),
                         [this, state](int a, int b) {
                             return stationRank(
                                        state,
                                        state->stations.data[a].station) <
                                    stationRank(
                                        state,
                                        state->stations.data[b].station);
                         });
        connect(stationFilter, &QLineEdit::textChanged, this,
                [this](const QString &text) { populate(text.trimmed()); });
        connect(stationList, &QListWidget::currentItemChanged, this,
                [this](QListWidgetItem *current) {
                    if (current != nullptr) {
                        selectedStation = current->data(Qt::UserRole)
                                              .toString();
                    } else {
                        selectedStation.clear();
                    }
                    updateSelectedLabel();
                });
        connect(stationList, &QListWidget::itemDoubleClicked, this,
                [this](QListWidgetItem *item) {
                    if (item != nullptr) {
                        selectedStation = item->data(Qt::UserRole)
                                              .toString();
                        updateSelectedLabel();
                    }
                    submit();
                });
        populate(QString());
    }

    QString createdId() const { return id; }

private:
    const RailsysState *state;
    QLineEdit *idEdit = nullptr;
    QLineEdit *stationFilter = nullptr;
    QListWidget *stationList = nullptr;
    QLabel *stationSelectedLabel = nullptr;
    QLabel *errorLabel = nullptr;
    QString id;
    QString selectedStation;
    std::vector<int> order;

    void updateSelectedLabel()
    {
        if (selectedStation.isEmpty()) {
            stationSelectedLabel->setText(
                QStringLiteral("已选当前站：未选择"));
            return;
        }
        const Station *st =
            findStation(state, selectedStation.toUtf8().constData());
        stationSelectedLabel->setText(
            st != nullptr
                ? QStringLiteral("已选当前站：%1（%2）")
                      .arg(selectedStation, qs(st->city))
                : QStringLiteral("已选当前站：%1").arg(selectedStation));
    }

    void populate(const QString &filter)
    {
        stationList->blockSignals(true);
        stationList->clear();
        int selectRow = -1;

        for (int idx : order) {
            const Station *st = &state->stations.data[idx];
            QString name = qs(st->station);
            QString city = qs(st->city);

            if (!filter.isEmpty() &&
                !name.contains(filter, Qt::CaseInsensitive) &&
                !city.contains(filter, Qt::CaseInsensitive)) {
                continue;
            }
            QListWidgetItem *item = new QListWidgetItem(
                QStringLiteral("%1    %2").arg(name, city),
                stationList);
            item->setData(Qt::UserRole, name);
            if (name == selectedStation) {
                selectRow = stationList->count() - 1;
            }
        }
        stationList->blockSignals(false);
        if (selectRow >= 0) {
            stationList->setCurrentRow(selectRow);
        } else if (!selectedStation.isEmpty() && !filter.isEmpty()) {
            bool stillVisible = false;

            for (int i = 0; i < stationList->count(); ++i) {
                if (stationList->item(i)->data(Qt::UserRole).toString() ==
                    selectedStation) {
                    stillVisible = true;
                    break;
                }
            }
            if (!stillVisible) {
                selectedStation.clear();
                updateSelectedLabel();
            }
        }
        if (stationList->count() == 0) {
            stationList->addItem(
                QStringLiteral("没有匹配的车站"));
        }
    }

    void submit()
    {
        QString trainId = idEdit->text().trimmed().toUpper();
        QString station = selectedStation;

        if (trainId.isEmpty()) {
            errorLabel->setText(QStringLiteral("请输入列车编号"));
            idEdit->setFocus();
            return;
        }
        if (station.isEmpty() ||
            findStation(state, station.toUtf8().constData()) == nullptr) {
            errorLabel->setText(QStringLiteral("请从列表中选择当前站"));
            stationFilter->setFocus();
            return;
        }
        RailsysState *mutableState =
            const_cast<RailsysState *>(state);
        RailsysError error;

        railsys_error_clear(&error);
        if (service_template_add(mutableState,
                                 trainId.toUtf8().constData(),
                                 station.toUtf8().constData(),
                                 &error) != 0) {
            errorLabel->setText(qs(error.message));
            return;
        }
        id = trainId;
        accept();
    }
};

// 选择路线发车对话框（路线库：每日计划路线 + 非每日自定义空路线）
class RoutePickDialog : public QDialog
{
public:
    RoutePickDialog(QWidget *parent, RailsysState *state,
                    const QString &trainId, const QString &currentStation)
        : QDialog(parent), state(state), trainId(trainId),
          currentStation(currentStation)
    {
        setWindowTitle(QStringLiteral("选择路线发车 - %1").arg(trainId));
        resize(1080, 680);
        QVBoxLayout *layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        layout->setSpacing(10);
        QLabel *head = new QLabel(
            QStringLiteral("列车 %1    当前站：%2\n"
                           "从路线库选择一条路线（含非每日计划的自定义空路线），"
                           "该列车将按路线经停站与发车时间开行今日车次。")
                .arg(trainId, currentStation),
            this);
        head->setObjectName(QStringLiteral("sectionTitle"));
        layout->addWidget(head);

        QHBoxLayout *filterRow = new QHBoxLayout();
        searchEdit = new QLineEdit(this);
        searchEdit->setClearButtonEnabled(true);
        searchEdit->setPlaceholderText(
            QStringLiteral("搜索路线编号 / 名称 / 起点 / 终点 / 经停站"));
        onlyHereBox = new QCheckBox(
            QStringLiteral("仅显示从当前站出发的路线"), this);
        onlyHereBox->setChecked(true);
        filterRow->addWidget(searchEdit, 1);
        filterRow->addWidget(onlyHereBox);
        layout->addLayout(filterRow);

        routeTable = makeTable(
            this, {"类型", "路线", "经停站数", "默认发车", "经停站"});
        layout->addWidget(routeTable, 1);

        QHBoxLayout *timeRow = new QHBoxLayout();
        timeRow->addWidget(new QLabel(QStringLiteral("发车时间:"), this));
        departEdit = new QTimeEdit(QTime(8, 0), this);
        departEdit->setDisplayFormat("HH:mm");
        timeRow->addWidget(departEdit);
        warningLabel = new QLabel(this);
        warningLabel->setObjectName(QStringLiteral("errorText"));
        timeRow->addWidget(warningLabel, 1);
        layout->addLayout(timeRow);

        QLabel *previewTitle = new QLabel(
            QStringLiteral("路线经停站："), this);
        previewTitle->setObjectName(QStringLiteral("muted"));
        layout->addWidget(previewTitle);
        previewLabel = new QLabel(this);
        previewLabel->setWordWrap(true);
        previewLabel->setObjectName(QStringLiteral("previewBox"));
        previewLabel->setMinimumHeight(64);
        layout->addWidget(previewLabel);

        QHBoxLayout *buttons = new QHBoxLayout();
        QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"), this);
        okBtn = new QPushButton(QStringLiteral("确认发车"), this);
        okBtn->setObjectName(QStringLiteral("success"));
        okBtn->setEnabled(false);
        buttons->addStretch();
        buttons->addWidget(cancelBtn);
        buttons->addWidget(okBtn);
        layout->addLayout(buttons);

        connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
        connect(searchEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refresh(); });
        connect(onlyHereBox, &QCheckBox::toggled, this,
                [this](bool) { refresh(); });
        connect(routeTable, &QTableWidget::itemSelectionChanged, this,
                [this]() { updateSelection(); });
        connect(routeTable, &QTableWidget::cellDoubleClicked, this,
                [this](int, int) {
                    if (okBtn->isEnabled()) {
                        submit();
                    }
                });
        connect(okBtn, &QPushButton::clicked, this,
                [this]() { submit(); });
        refresh();
    }

    bool created = false;

private:
    RailsysState *state;
    QString trainId;
    QString currentStation;
    QLineEdit *searchEdit = nullptr;
    QCheckBox *onlyHereBox = nullptr;
    QTableWidget *routeTable = nullptr;
    QTimeEdit *departEdit = nullptr;
    QLabel *warningLabel = nullptr;
    QLabel *previewLabel = nullptr;
    QPushButton *okBtn = nullptr;
    QVector<int> routeIndices;

    int selectedRouteIndex() const
    {
        int row = routeTable->currentRow();

        if (row < 0 || row >= routeIndices.size()) {
            return -1;
        }
        return routeIndices[row];
    }

    void refresh()
    {
        QString search = searchEdit->text().trimmed();
        bool onlyHere = onlyHereBox->isChecked();
        int keepRow = routeTable->currentRow();
        int keepIdx = -1;

        if (keepRow >= 0 && keepRow < routeIndices.size()) {
            keepIdx = routeIndices[keepRow];
        }
        routeIndices.clear();
        routeTable->setRowCount(0);
        for (int i = 0; i < state->routes.length; ++i) {
            const RouteDef *p = &state->routes.data[i];
            QString stopsJoined;

            if (onlyHere && currentStation != qs(p->from)) {
                continue;
            }
            for (int k = 0; k < p->stop_count; ++k) {
                if (!stopsJoined.isEmpty()) {
                    stopsJoined += QStringLiteral(" → ");
                }
                stopsJoined += qs(p->stops[k]);
            }
            if (!search.isEmpty() &&
                !qs(p->id).contains(search, Qt::CaseInsensitive) &&
                !qs(p->name).contains(search, Qt::CaseInsensitive) &&
                !qs(p->from).contains(search, Qt::CaseInsensitive) &&
                !qs(p->to).contains(search, Qt::CaseInsensitive) &&
                !stopsJoined.contains(search, Qt::CaseInsensitive)) {
                continue;
            }
            int r = routeTable->rowCount();

            routeTable->insertRow(r);
            routeIndices.push_back(i);
            routeTable->setItem(
                r, 0,
                readOnlyItem(p->is_daily ? QStringLiteral("每日计划")
                                          : QStringLiteral("非每日计划")));
            routeTable->setItem(
                r, 1,
                readOnlyItem(QStringLiteral("%1  %2 → %3")
                                 .arg(qs(p->name), qs(p->from),
                                      qs(p->to))));
            routeTable->setItem(
                r, 2,
                readOnlyItem(QString::number(p->stop_count)));
            routeTable->setItem(r, 3, readOnlyItem(qs(p->depart)));
            routeTable->setItem(
                r, 4,
                readOnlyItem(stopsJoined.isEmpty()
                                 ? QStringLiteral("%1 → %2")
                                       .arg(qs(p->from), qs(p->to))
                                 : stopsJoined));
            if (currentStation != qs(p->from)) {
                routeTable->item(r, 1)->setForeground(QColor("#9ca3af"));
            } else if (p->is_daily == 0) {
                routeTable->item(r, 0)->setForeground(QColor("#b45309"));
            }
        }
        routeTable->resizeColumnsToContents();
        routeTable->setColumnWidth(4, 360);
        if (routeTable->rowCount() == 0) {
            previewLabel->setText(
                onlyHere
                    ? QStringLiteral("当前站 %1 没有可选路线，取消勾选“仅显示从当前站出发的路线”查看全部路线。")
                          .arg(currentStation)
                    : QStringLiteral("没有匹配的路线"));
            warningLabel->clear();
            okBtn->setEnabled(false);
        } else {
            int selectRow = 0;

            for (int r = 0; r < routeIndices.size(); ++r) {
                if (routeIndices[r] == keepIdx) {
                    selectRow = r;
                    break;
                }
            }
            routeTable->selectRow(selectRow);
            updateSelection();
        }
    }

    void updateSelection()
    {
        int idx = selectedRouteIndex();

        if (idx < 0) {
            previewLabel->clear();
            warningLabel->clear();
            okBtn->setEnabled(false);
            return;
        }
        const RouteDef *p = &state->routes.data[idx];
        QStringList stops;

        for (int k = 0; k < p->stop_count; ++k) {
            stops << qs(p->stops[k]);
        }
        previewLabel->setText(
            stops.isEmpty()
                ? QStringLiteral("%1 → %2（共 2 站）")
                      .arg(qs(p->from), qs(p->to))
                : stops.join(QStringLiteral(" → ")));
        int dep = hmToMinutes(p->depart);

        if (dep >= 0) {
            departEdit->setTime(QTime(dep / 60, dep % 60));
        }
        if (currentStation != qs(p->from)) {
            warningLabel->setText(
                QStringLiteral("当前站（%1）与出发站（%2）不同，无法发车")
                    .arg(currentStation, qs(p->from)));
            okBtn->setEnabled(false);
        } else if (qs(p->from) == qs(p->to)) {
            warningLabel->setText(
                QStringLiteral("出发站与终点站相同，无法发车"));
            okBtn->setEnabled(false);
        } else {
            warningLabel->clear();
            okBtn->setEnabled(true);
        }
    }

    void submit()
    {
        int idx = selectedRouteIndex();
        RailsysError error;

        if (idx < 0) {
            return;
        }
        QString depart = departEdit->time().toString("HH:mm");
        if (service_create_train_on_route_def(
                state, trainId.toUtf8().constData(),
                state->routes.data[idx].id, depart.toUtf8().constData(),
                &error) != 0) {
            QMessageBox::warning(this, QStringLiteral("发车失败"),
                                 qs(error.message));
            return;
        }
        created = true;
        accept();
    }
};

// 新建路线对话框（非每日计划，初始为空路线）
class CreateRouteDialog : public QDialog
{
public:
    CreateRouteDialog(QWidget *parent, RailsysState *state)
        : QDialog(parent), state(state)
    {
        setWindowTitle(QStringLiteral("新建自定义路线"));
        resize(900, 620);
        QVBoxLayout *layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        layout->setSpacing(10);
        QLabel *head = new QLabel(
            QStringLiteral("新建非每日计划路线（空路线，创建后可选择列车运行）"),
            this);
        head->setObjectName(QStringLiteral("sectionTitle"));
        layout->addWidget(head);

        QFormLayout *baseForm = new QFormLayout();
        baseForm->setSpacing(9);
        nameEdit = new QLineEdit(this);
        nameEdit->setPlaceholderText(
            QStringLiteral("选填，例如 京杭线；留空自动使用“起点—终点”"));
        departEdit = new QTimeEdit(QTime(8, 0), this);
        departEdit->setDisplayFormat("HH:mm");
        baseForm->addRow(QStringLiteral("路线名称"), nameEdit);
        baseForm->addRow(QStringLiteral("默认发车时间"), departEdit);
        layout->addLayout(baseForm);

        QHBoxLayout *pickers = new QHBoxLayout();
        pickers->setSpacing(14);

        QGroupBox *fromBox = new QGroupBox(
            QStringLiteral("起点站 *"), this);
        QVBoxLayout *fromLayout = new QVBoxLayout(fromBox);
        fromLayout->setSpacing(7);
        fromFilter = new QLineEdit(fromBox);
        fromFilter->setClearButtonEnabled(true);
        fromFilter->setPlaceholderText(
            QStringLiteral("输入站名或城市筛选，例如 北京 / 杭州"));
        fromList = new QListWidget(fromBox);
        fromList->setSelectionMode(QAbstractItemView::SingleSelection);
        fromList->setMinimumHeight(220);
        fromSelectedLabel = new QLabel(
            QStringLiteral("已选起点：未选择"), fromBox);
        fromSelectedLabel->setObjectName(QStringLiteral("routeBox"));
        fromLayout->addWidget(fromFilter);
        fromLayout->addWidget(fromList, 1);
        fromLayout->addWidget(fromSelectedLabel);
        pickers->addWidget(fromBox, 1);

        QGroupBox *toBox = new QGroupBox(
            QStringLiteral("终点站 *"), this);
        QVBoxLayout *toLayout = new QVBoxLayout(toBox);
        toLayout->setSpacing(7);
        toFilter = new QLineEdit(toBox);
        toFilter->setClearButtonEnabled(true);
        toFilter->setPlaceholderText(
            QStringLiteral("输入站名或城市筛选，例如 上海 / 成都"));
        toList = new QListWidget(toBox);
        toList->setSelectionMode(QAbstractItemView::SingleSelection);
        toList->setMinimumHeight(220);
        toSelectedLabel = new QLabel(
            QStringLiteral("已选终点：未选择"), toBox);
        toSelectedLabel->setObjectName(QStringLiteral("routeBox"));
        toLayout->addWidget(toFilter);
        toLayout->addWidget(toList, 1);
        toLayout->addWidget(toSelectedLabel);
        pickers->addWidget(toBox, 1);
        layout->addLayout(pickers, 1);

        QLabel *tip = new QLabel(
            QStringLiteral("站点通过带筛选的列表点选（与创建列车选择当前站方式相同）；"
                           "经停站将按现有路网最短路径自动生成，路线端点必须为特等站或一等站。"),
            this);
        tip->setObjectName(QStringLiteral("muted"));
        tip->setWordWrap(true);
        layout->addWidget(tip);
        errorLabel = new QLabel(this);
        errorLabel->setObjectName(QStringLiteral("errorText"));
        layout->addWidget(errorLabel);
        QDialogButtonBox *box = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        connect(box, &QDialogButtonBox::accepted, this,
                [this]() { submit(); });
        connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(box);

        for (int i = 0; i < state->stations.length; ++i) {
            order.push_back(i);
        }
        std::stable_sort(order.begin(), order.end(),
                         [this, state](int a, int b) {
                             return stationRank(
                                        state,
                                        state->stations.data[a].station) <
                                    stationRank(state,
                                                state->stations.data[b].station);
                         });
        connect(fromFilter, &QLineEdit::textChanged, this,
                [this](const QString &text) {
                    populateList(fromList, text.trimmed(), true);
                });
        connect(toFilter, &QLineEdit::textChanged, this,
                [this](const QString &text) {
                    populateList(toList, text.trimmed(), false);
                });
        connect(fromList, &QListWidget::currentItemChanged, this,
                [this](QListWidgetItem *current) {
                    if (current != nullptr) {
                        selectedFrom =
                            current->data(Qt::UserRole).toString();
                    } else {
                        selectedFrom.clear();
                    }
                    updateSelectedLabels();
                });
        connect(toList, &QListWidget::currentItemChanged, this,
                [this](QListWidgetItem *current) {
                    if (current != nullptr) {
                        selectedTo =
                            current->data(Qt::UserRole).toString();
                    } else {
                        selectedTo.clear();
                    }
                    updateSelectedLabels();
                });
        populateList(fromList, QString(), true);
        populateList(toList, QString(), false);
    }

    QString routeName;

private:
    RailsysState *state;
    QLineEdit *nameEdit = nullptr;
    QTimeEdit *departEdit = nullptr;
    QLineEdit *fromFilter = nullptr;
    QLineEdit *toFilter = nullptr;
    QListWidget *fromList = nullptr;
    QListWidget *toList = nullptr;
    QLabel *fromSelectedLabel = nullptr;
    QLabel *toSelectedLabel = nullptr;
    QLabel *errorLabel = nullptr;
    QString selectedFrom;
    QString selectedTo;
    std::vector<int> order;

    void populateList(QListWidget *list, const QString &filter,
                      bool isFrom)
    {
        const QString &selected = isFrom ? selectedFrom : selectedTo;

        list->blockSignals(true);
        list->clear();
        int selectRow = -1;

        for (int idx : order) {
            const Station *st = &state->stations.data[idx];
            QString name = qs(st->station);
            QString city = qs(st->city);

            if (!filter.isEmpty() &&
                !name.contains(filter, Qt::CaseInsensitive) &&
                !city.contains(filter, Qt::CaseInsensitive)) {
                continue;
            }
            QListWidgetItem *item = new QListWidgetItem(
                QStringLiteral("%1    %2").arg(name, city), list);
            item->setData(Qt::UserRole, name);
            if (name == selected) {
                selectRow = list->count() - 1;
            }
        }
        list->blockSignals(false);
        if (selectRow >= 0) {
            list->setCurrentRow(selectRow);
        } else if (!selected.isEmpty() && !filter.isEmpty()) {
            bool visible = false;

            for (int i = 0; i < list->count(); ++i) {
                if (list->item(i)->data(Qt::UserRole).toString() ==
                    selected) {
                    visible = true;
                    break;
                }
            }
            if (!visible) {
                if (isFrom) {
                    selectedFrom.clear();
                } else {
                    selectedTo.clear();
                }
                updateSelectedLabels();
            }
        }
        if (list->count() == 0) {
            list->addItem(QStringLiteral("没有匹配的车站"));
        }
    }

    void updateSelectedLabels()
    {
        const Station *stFrom =
            selectedFrom.isEmpty()
                ? nullptr
                : findStation(state, selectedFrom.toUtf8().constData());
        const Station *stTo =
            selectedTo.isEmpty()
                ? nullptr
                : findStation(state, selectedTo.toUtf8().constData());

        fromSelectedLabel->setText(
            selectedFrom.isEmpty()
                ? QStringLiteral("已选起点：未选择")
                : QStringLiteral("已选起点：%1（%2）")
                      .arg(selectedFrom,
                           stFrom != nullptr ? qs(stFrom->city)
                                             : QString()));
        toSelectedLabel->setText(
            selectedTo.isEmpty()
                ? QStringLiteral("已选终点：未选择")
                : QStringLiteral("已选终点：%1（%2）")
                      .arg(selectedTo,
                           stTo != nullptr ? qs(stTo->city)
                                           : QString()));
    }

    void submit()
    {
        RailsysError error;
        QString from = selectedFrom;
        QString to = selectedTo;
        QString depart = departEdit->time().toString("HH:mm");

        if (from.isEmpty()) {
            errorLabel->setText(QStringLiteral("请从左侧列表选择起点站"));
            fromFilter->setFocus();
            return;
        }
        if (to.isEmpty()) {
            errorLabel->setText(QStringLiteral("请从右侧列表选择终点站"));
            toFilter->setFocus();
            return;
        }
        railsys_error_clear(&error);
        if (service_route_add(
                state,
                nameEdit->text().trimmed().toUtf8().constData(),
                from.toUtf8().constData(),
                to.toUtf8().constData(),
                depart.toUtf8().constData(), &error) != 0) {
            errorLabel->setText(qs(error.message));
            return;
        }
        routeName = nameEdit->text().trimmed().isEmpty()
                        ? QStringLiteral("%1—%2").arg(from, to)
                        : nameEdit->text().trimmed();
        accept();
    }
};

// 修改行程对话框：使用现有列车替换执行列车，可更换路线与出发时间
class TrainTripDialog : public QDialog
{
public:
    TrainTripDialog(QWidget *parent, RailsysState *state,
                    const Train *oldTrain)
        : QDialog(parent), state(state), old(*oldTrain)
    {
        snprintf(oldId, sizeof(oldId), "%s", oldTrain->id);
        for (int i = 0; i < state->passengers.length; ++i) {
            if (strcmp(state->passengers.data[i].train_id, oldId) == 0) {
                ++paxCount;
            }
        }
        for (int i = 0; i < state->bookings.length; ++i) {
            if (strcmp(state->bookings.data[i].train_id, oldId) == 0) {
                ++bookingCount;
            }
        }
        hasRecords = paxCount > 0 || bookingCount > 0;
        setWindowTitle(QStringLiteral("修改行程 - %1").arg(qs(oldId)));
        resize(780, 640);
        QVBoxLayout *layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        layout->setSpacing(10);

        QLabel *head = new QLabel(
            QStringLiteral("修改 %1 的每日行程  %2 → %3")
                .arg(qs(oldId), qs(old.from), qs(old.to)),
            this);
        head->setObjectName(QStringLiteral("sectionTitle"));
        layout->addWidget(head);

        QLabel *currentInfo = new QLabel(
            QStringLiteral("当前：%1 → %2   发车 %3   到达 %4   经停 %5 站")
                .arg(qs(old.from), qs(old.to), qs(old.depart),
                     qs(old.arrive))
                .arg(old.stop_count),
            this);
        currentInfo->setObjectName(QStringLiteral("previewBox"));
        currentInfo->setWordWrap(true);
        layout->addWidget(currentInfo);

        if (hasRecords) {
            QLabel *lockTip = new QLabel(
                QStringLiteral("该车次已有 %1 位乘客、%2 条售票记录，"
                               "按规则只能修改出发时间，不能更换列车或路线。")
                    .arg(paxCount)
                    .arg(bookingCount),
                this);
            lockTip->setObjectName(QStringLiteral("errorText"));
            lockTip->setWordWrap(true);
            layout->addWidget(lockTip);
        }

        QFormLayout *form = new QFormLayout();
        form->setSpacing(10);
        trainCombo = new QComboBox(this);
        trainCombo->addItem(
            QStringLiteral("%1（当前执行列车）").arg(qs(oldId)), qs(oldId));
        {
            std::vector<QString> candidates;
            std::vector<QString> spareIds;

            for (int i = 0; i < state->templates.length; ++i) {
                const Train *tpl = &state->templates.data[i];

                if (strcmp(tpl->id, oldId) == 0) {
                    continue;
                }
                {
                    char effective_station[32];

                    if (daily_template_station(state, tpl->id,
                                               state->current_date,
                                               effective_station) != 0) {
                        snprintf(effective_station,
                                 sizeof(effective_station), "%s",
                                 tpl->current_station);
                    }
                    if (strcmp(effective_station, old.from) != 0) {
                        continue;
                    }
                }
                if (train_index_lookup(state, tpl->id) != nullptr) {
                    continue;
                }
                if (!trainHasFormation(state, tpl->id)) {
                    continue;
                }
                spareIds.push_back(qs(tpl->id));
            }
            std::stable_sort(spareIds.begin(), spareIds.end(),
                             [this](const QString &a, const QString &b) {
                                 bool sameA =
                                     a.toUtf8().constData()[0] == oldId[0];
                                 bool sameB =
                                     b.toUtf8().constData()[0] == oldId[0];

                                 if (sameA != sameB) {
                                     return sameA;
                                 }
                                 return a < b;
                             });
            for (const QString &sid : spareIds) {
                trainCombo->addItem(
                    QStringLiteral("%1（现有空闲列车，已编组）").arg(sid),
                    sid);
            }
        }
        routeCombo = new QComboBox(this);
        routeCombo->addItem(
            QStringLiteral("保持当前路线（%1 → %2，%3 站）")
                .arg(qs(old.from), qs(old.to))
                .arg(old.stop_count),
            QString());
        {
            int restoreIndex = 0;

            for (int i = 0; i < state->routes.length; ++i) {
                const RouteDef *r = &state->routes.data[i];

                if (strcmp(r->from, old.from) != 0) {
                    continue;
                }
                routeCombo->addItem(
                    QStringLiteral("%1  %2  %3 → %4（%5 站，默认 %6）")
                        .arg(qs(r->id), qs(r->name), qs(r->from),
                             qs(r->to))
                        .arg(r->stop_count)
                        .arg(qs(r->depart)),
                    qs(r->id));
                if (r->stop_count == old.stop_count &&
                    strcmp(r->to, old.to) == 0) {
                    bool same = true;

                    for (int k = 0; k < r->stop_count; ++k) {
                        if (strcmp(r->stops[k], old.stop_station[k]) !=
                            0) {
                            same = false;
                            break;
                        }
                    }
                    if (same) {
                        restoreIndex = routeCombo->count() - 1;
                    }
                }
            }
            routeCombo->setCurrentIndex(restoreIndex);
        }
        departEdit = new QTimeEdit(QTime(6, 0), this);
        departEdit->setDisplayFormat("HH:mm");
        {
            int dep = hmToMinutes(old.depart);

            if (dep >= 0) {
                departEdit->setTime(QTime(dep / 60, dep % 60));
            }
        }
        form->addRow(QStringLiteral("执行列车"), trainCombo);
        form->addRow(QStringLiteral("运行路线"), routeCombo);
        form->addRow(QStringLiteral("出发时间"), departEdit);
        layout->addLayout(form);

        if (hasRecords) {
            trainCombo->setEnabled(false);
            routeCombo->setEnabled(false);
        }

        previewLabel = new QLabel(this);
        previewLabel->setObjectName(QStringLiteral("previewBox"));
        previewLabel->setWordWrap(true);
        previewLabel->setMinimumHeight(66);
        layout->addWidget(previewLabel);

        QLabel *tip = new QLabel(
            QStringLiteral("说明：列车必须当前停靠在本行程出发站；"
                           "更换列车或路线后原列车恢复为空闲，新车次按所选路线经停站与出发时间自动重算到达时刻；"
                           "若已有乘客/售票记录则仅可修改出发时间。"),
            this);
        tip->setObjectName(QStringLiteral("muted"));
        tip->setWordWrap(true);
        layout->addWidget(tip);

        errorLabel = new QLabel(this);
        errorLabel->setObjectName(QStringLiteral("errorText"));
        layout->addWidget(errorLabel);

        QHBoxLayout *buttons = new QHBoxLayout();
        QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"), this);
        QPushButton *okBtn = new QPushButton(
            QStringLiteral("确认修改"), this);
        okBtn->setObjectName(QStringLiteral("primary"));
        buttons->addStretch();
        buttons->addWidget(cancelBtn);
        buttons->addWidget(okBtn);
        layout->addLayout(buttons);

        connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
        connect(okBtn, &QPushButton::clicked, this, [this]() { submit(); });
        connect(trainCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this](int) { updatePreview(); });
        connect(routeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this, state](int) {
                    if (hasRecords) {
                        return;
                    }
                    int idx = routeCombo->currentIndex();
                    if (idx > 0) {
                        QString rid = routeCombo->currentData().toString();
                        for (int i = 0; i < state->routes.length; ++i) {
                            if (qs(state->routes.data[i].id) == rid) {
                                int dep = hmToMinutes(
                                    state->routes.data[i].depart);
                                if (dep >= 0) {
                                    departEdit->setTime(
                                        QTime(dep / 60, dep % 60));
                                }
                                break;
                            }
                        }
                    }
                    updatePreview();
                });
        connect(departEdit, &QTimeEdit::timeChanged, this,
                [this](const QTime &) { updatePreview(); });
        updatePreview();
    }

    bool changed = false;
    QString resultTrainId;

private:
    RailsysState *state;
    Train old;
    char oldId[16];
    int paxCount = 0;
    int bookingCount = 0;
    bool hasRecords = false;
    QComboBox *trainCombo = nullptr;
    QComboBox *routeCombo = nullptr;
    QTimeEdit *departEdit = nullptr;
    QLabel *previewLabel = nullptr;
    QLabel *errorLabel = nullptr;

    bool resolvePreview(const char **fromOut, const char **toOut,
                        const char *const **stopsOut, int *countOut,
                        const RouteDef **routeOut, int *depOut)
    {
        static const RouteDef *route = nullptr;
        static const char *stops[MAX_ROUTE_STOPS];
        int idx = routeCombo->currentIndex();
        QString rid = routeCombo->currentData().toString();

        (void)idx;
        *fromOut = old.from;
        *toOut = old.to;
        *countOut = old.stop_count;
        route = nullptr;
        for (int k = 0; k < old.stop_count; ++k) {
            stops[k] = old.stop_station[k];
        }
        if (!rid.isEmpty() && !hasRecords) {
            for (int i = 0; i < state->routes.length; ++i) {
                if (qs(state->routes.data[i].id) == rid) {
                    route = &state->routes.data[i];
                    break;
                }
            }
            if (route != nullptr) {
                *toOut = route->to;
                *countOut = route->stop_count;
                for (int k = 0; k < route->stop_count; ++k) {
                    stops[k] = route->stops[k];
                }
            }
        }
        *stopsOut = stops;
        *routeOut = route;
        *depOut = hmToMinutes(departEdit->time()
                                  .toString(QStringLiteral("HH:mm"))
                                  .toUtf8()
                                  .constData());
        return true;
    }

    void updatePreview()
    {
        if (previewLabel == nullptr) {
            return;
        }
        QString trainId = trainCombo->currentData().toString();
        QString depart = departEdit->time().toString(QStringLiteral("HH:mm"));
        const char *from = old.from;
        const char *to = old.to;
        const char *const *stops = nullptr;
        const RouteDef *route = nullptr;
        int stopCount = old.stop_count;
        int depMin = 0;
        Train temp;
        RailsysError error;
        QString text;
        RailsysError localError;
        QString stopsText;

        railsys_error_clear(&localError);
        resolvePreview(&from, &to, &stops, &stopCount, &route, &depMin);
        memset(&temp, 0, sizeof(temp));
        snprintf(temp.id, sizeof(temp.id), "%s",
                 trainId.toUtf8().constData());
        snprintf(temp.from, sizeof(temp.from), "%s", from);
        snprintf(temp.to, sizeof(temp.to), "%s", to);
        snprintf(temp.depart, sizeof(temp.depart), "%s",
                 depart.toUtf8().constData());
        snprintf(temp.current_station, sizeof(temp.current_station),
                 "%s", from);
        if (stopCount > 0) {
            if (route_plan_explicit(state, &temp, stops, stopCount,
                                    &localError) != 0) {
                previewLabel->setText(
                    QStringLiteral("路线不可用：%1")
                        .arg(qs(localError.message)));
                return;
            }
            for (int k = 0; k < stopCount; ++k) {
                if (k > 0) {
                    stopsText += QStringLiteral(" → ");
                }
                stopsText += qs(stops[k]);
            }
        } else if (route_plan_train(state, &temp, &localError) == 0) {
            for (int k = 0; k < temp.stop_count; ++k) {
                if (k > 0) {
                    stopsText += QStringLiteral(" → ");
                }
                stopsText += qs(temp.stop_station[k]);
            }
        } else {
            previewLabel->setText(
                QStringLiteral("路线不可用：%1")
                    .arg(qs(localError.message)));
            return;
        }
        text = QStringLiteral("执行列车：%1\n出发：%2    预计到达：%3\n经停：%4")
                   .arg(trainId, depart, qs(temp.arrive), stopsText);
        previewLabel->setText(text);
        errorLabel->clear();
        (void)error;
    }

    void submit()
    {
        QString trainId = trainCombo->currentData().toString();
        QString routeId = routeCombo->currentData().toString();
        QString depart = departEdit->time().toString(QStringLiteral("HH:mm"));
        RailsysError error;

        if (service_train_trip_update(
                state, oldId, trainId.toUtf8().constData(),
                routeId.toUtf8().constData(),
                depart.toUtf8().constData(), &error) != 0) {
            errorLabel->setText(qs(error.message));
            return;
        }
        resultTrainId = trainId;
        changed = true;
        accept();
    }
};


} // namespace

AdminWindow::AdminWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("railsys 管理员系统"));
    resize(1320, 840);
    setMinimumSize(1120, 720);
    memset(&state, 0, sizeof(state));
    railsys_state_init(&state);

    QWidget *central = new QWidget(this);
    QVBoxLayout *root = new QVBoxLayout(central);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(8);

    // 顶部标题与日期栏
    QWidget *hero = new QWidget(central);
    hero->setObjectName(QStringLiteral("hero"));
    QHBoxLayout *heroLayout = new QHBoxLayout(hero);
    heroLayout->setContentsMargins(20, 12, 16, 12);
    heroLayout->setSpacing(10);

    QVBoxLayout *titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    QLabel *heroTitle = new QLabel(QStringLiteral("管理员系统"), hero);
    heroTitle->setObjectName(QStringLiteral("heroTitle"));
    heroSub = new QLabel(QStringLiteral("全国铁路客运运营调度"), hero);
    heroSub->setObjectName(QStringLiteral("heroSub"));
    titleCol->addWidget(heroTitle);
    titleCol->addWidget(heroSub);
    heroLayout->addLayout(titleCol);
    heroLayout->addSpacing(16);

    QPushButton *prevBtn = new QPushButton(QStringLiteral("‹"), hero);
    prevBtn->setToolTip(QStringLiteral("前一天"));
    prevBtn->setFixedWidth(34);
    dateEdit = new QDateEdit(hero);
    dateEdit->setCalendarPopup(true);
    dateEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    QPushButton *nextBtn = new QPushButton(QStringLiteral("›"), hero);
    nextBtn->setToolTip(QStringLiteral("后一天"));
    nextBtn->setFixedWidth(34);
    QPushButton *todayBtn = new QPushButton(QStringLiteral("今天"), hero);
    QPushButton *refreshBtn = new QPushButton(QStringLiteral("刷新"), hero);
    heroLayout->addWidget(prevBtn);
    heroLayout->addWidget(dateEdit);
    heroLayout->addWidget(nextBtn);
    heroLayout->addWidget(todayBtn);
    heroLayout->addWidget(refreshBtn);
    heroLayout->addSpacing(8);
    summaryLabel = new QLabel(hero);
    summaryLabel->setObjectName(QStringLiteral("heroChip"));
    heroLayout->addWidget(summaryLabel);
    heroLayout->addStretch();
    QPushButton *backBtn = new QPushButton(
        QStringLiteral("返回主菜单"), hero);
    backBtn->setCursor(Qt::PointingHandCursor);
    heroLayout->addWidget(backBtn);
    root->addWidget(hero);

    connect(prevBtn, &QPushButton::clicked, this,
            [this]() { changeDate(-1); });
    connect(nextBtn, &QPushButton::clicked, this,
            [this]() { changeDate(1); });
    connect(todayBtn, &QPushButton::clicked, this,
            [this]() { goToday(); });
    connect(refreshBtn, &QPushButton::clicked, this,
            [this]() { reloadDate(currentDate); });
    connect(backBtn, &QPushButton::clicked, this,
            [this]() { close(); });
    connect(dateEdit, &QDateEdit::dateChanged, this,
            [this](const QDate &date) {
                if (updatingDate || !loaded) {
                    return;
                }
                QString text = date.toString(QStringLiteral("yyyy-MM-dd"));
                if (text != currentDate) {
                    reloadDate(text);
                }
            });

    {
        char todayBuf[DATE_TEXT];

        date_today(todayBuf);
        QDate todayDate = QDate::fromString(qs(todayBuf),
                                           QStringLiteral("yyyy-MM-dd"));
        updatingDate = true;
        dateEdit->setDateRange(todayDate.addDays(-7),
                               todayDate.addDays(15));
        dateEdit->setDate(todayDate);
        updatingDate = false;
    }

    QShortcut *refreshShortcut =
        new QShortcut(QKeySequence::Refresh, this);
    connect(refreshShortcut, &QShortcut::activated, this,
            [this]() { reloadDate(currentDate); });

    tabs = new QTabWidget(this);
    root->addWidget(tabs, 1);

    auto addScrollableTab = [this](QWidget *page, const QString &title,
                                   int minHeight) {
        QScrollArea *scroll = new QScrollArea();
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        page->setMinimumHeight(minHeight);
        scroll->setWidget(page);
        tabs->addTab(scroll, title);
    };

    // ---- 车次页 ----
    {
        QWidget *page = new QWidget();
        QVBoxLayout *layout = new QVBoxLayout(page);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(10);
        QHBoxLayout *filter = new QHBoxLayout();
        trainFromEdit = new QLineEdit();
        trainToEdit = new QLineEdit();
        trainIdEdit = new QLineEdit();
        trainFromEdit->setPlaceholderText(QStringLiteral("起点筛选"));
        trainToEdit->setPlaceholderText(QStringLiteral("终点筛选"));
        trainIdEdit->setPlaceholderText(QStringLiteral("车次筛选"));
        trainFromEdit->setClearButtonEnabled(true);
        trainToEdit->setClearButtonEnabled(true);
        trainIdEdit->setClearButtonEnabled(true);
        filter->addWidget(trainFromEdit);
        filter->addWidget(trainToEdit);
        filter->addWidget(trainIdEdit);
        QPushButton *clearFilterBtn = new QPushButton(
            QStringLiteral("清空筛选"));
        filter->addWidget(clearFilterBtn);
        layout->addLayout(filter);
        trainTable = makeTable(page, {"车次", "起点", "终点", "出发",
                                      "到达", "当前站", "总座", "已占",
                                      "空余", "状态"});
        layout->addWidget(trainTable, 1);
        QHBoxLayout *buttons = new QHBoxLayout();
        QPushButton *routeBtn = new QPushButton(QStringLiteral("路线详情"));
        routeBtn->setCursor(Qt::PointingHandCursor);
        QPushButton *paxBtn = new QPushButton(QStringLiteral("查看该车乘客"));
        paxBtn->setCursor(Qt::PointingHandCursor);
        QPushButton *editBtn = new QPushButton(QStringLiteral("修改行程"));
        QPushButton *delBtn = new QPushButton(QStringLiteral("删除车次"));
        delBtn->setObjectName(QStringLiteral("danger"));
        delBtn->setCursor(Qt::PointingHandCursor);
        buttons->addWidget(routeBtn);
        buttons->addWidget(paxBtn);
        buttons->addWidget(editBtn);
        buttons->addWidget(delBtn);
        buttons->addStretch();
        layout->addLayout(buttons);
        addScrollableTab(page, QStringLiteral("车次"), 700);
        auto refresh = [this]() { refreshTrains(); };
        connect(trainFromEdit, &QLineEdit::textChanged, this,
                [refresh](const QString &) { refresh(); });
        connect(trainToEdit, &QLineEdit::textChanged, this,
                [refresh](const QString &) { refresh(); });
        connect(trainIdEdit, &QLineEdit::textChanged, this,
                [refresh](const QString &) { refresh(); });
        connect(routeBtn, &QPushButton::clicked, this,
                [this]() { showTrainRoute(); });
        connect(trainTable, &QTableWidget::cellDoubleClicked, this,
                [this](int, int) { showTrainRoute(); });
        connect(editBtn, &QPushButton::clicked, this,
                [this]() { editTrip(); });
        connect(delBtn, &QPushButton::clicked, this,
                [this]() { deleteTrain(); });
        connect(clearFilterBtn, &QPushButton::clicked, this,
                [this]() {
                    trainFromEdit->clear();
                    trainToEdit->clear();
                    trainIdEdit->clear();
                });
        connect(paxBtn, &QPushButton::clicked, this, [this]() {
            const Train *train = selectedTrain();

            if (train == nullptr) {
                showMessage(QStringLiteral("请先选择车次"), true);
                return;
            }
            if (passengerSearchEdit != nullptr) {
                passengerSearchEdit->setText(qs(train->id));
            }
            tabs->setCurrentIndex(6);
        });
    }

    // ---- 列车页 ----
    {
        QWidget *page = new QWidget();
        QVBoxLayout *layout = new QVBoxLayout(page);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(10);
        QHBoxLayout *filter = new QHBoxLayout();
        templateIdFilterEdit = new QLineEdit();
        templateStationFilterEdit = new QLineEdit();
        templateRouteFilterEdit = new QLineEdit();
        templateStatusFilterEdit = new QLineEdit();
        templateIdFilterEdit->setPlaceholderText(
            QStringLiteral("车次编号筛选"));
        templateStationFilterEdit->setPlaceholderText(
            QStringLiteral("当前站筛选"));
        templateRouteFilterEdit->setPlaceholderText(
            QStringLiteral("路线/经停站筛选"));
        templateStatusFilterEdit->setPlaceholderText(
            QStringLiteral("状态筛选（未开行/运行中/已到达）"));
        templateIdFilterEdit->setClearButtonEnabled(true);
        templateStationFilterEdit->setClearButtonEnabled(true);
        templateRouteFilterEdit->setClearButtonEnabled(true);
        templateStatusFilterEdit->setClearButtonEnabled(true);
        QPushButton *clearTemplateFilterBtn = new QPushButton(
            QStringLiteral("清空筛选"));
        clearTemplateFilterBtn->setCursor(Qt::PointingHandCursor);
        filter->addWidget(templateIdFilterEdit);
        filter->addWidget(templateStationFilterEdit);
        filter->addWidget(templateRouteFilterEdit);
        filter->addWidget(templateStatusFilterEdit);
        filter->addWidget(clearTemplateFilterBtn);
        layout->addLayout(filter);

        QHBoxLayout *categoryRow = new QHBoxLayout();
        categoryRow->addWidget(new QLabel(QStringLiteral("筛选分类:")));
        templateTypeCombo = new QComboBox();
        templateTypeCombo->addItem(QStringLiteral("全部类型"), QString());
        templateTypeCombo->addItem(QStringLiteral("G 高铁"), QStringLiteral("G"));
        templateTypeCombo->addItem(QStringLiteral("D 动车"), QStringLiteral("D"));
        templateTypeCombo->addItem(QStringLiteral("C 城际"), QStringLiteral("C"));
        templateTypeCombo->addItem(QStringLiteral("K 普速"), QStringLiteral("K"));
        templateStatusCombo = new QComboBox();
        templateStatusCombo->addItem(QStringLiteral("全部开行状态"),
                                     QStringLiteral("all"));
        templateStatusCombo->addItem(QStringLiteral("未开行"),
                                     QStringLiteral("not_opened"));
        templateStatusCombo->addItem(QStringLiteral("未发车"),
                                     QStringLiteral("not_departed"));
        templateStatusCombo->addItem(QStringLiteral("运行中"),
                                     QStringLiteral("running"));
        templateStatusCombo->addItem(QStringLiteral("已到达"),
                                     QStringLiteral("arrived"));
        templateFormationCombo = new QComboBox();
        templateFormationCombo->addItem(QStringLiteral("全部编组状态"),
                                        QStringLiteral("all"));
        templateFormationCombo->addItem(QStringLiteral("已编组"),
                                        QStringLiteral("formed"));
        templateFormationCombo->addItem(QStringLiteral("未编组"),
                                        QStringLiteral("unformed"));
        templateSourceCombo = new QComboBox();
        templateSourceCombo->addItem(QStringLiteral("全部来源"),
                                     QStringLiteral("all"));
        templateSourceCombo->addItem(QStringLiteral("每日计划"),
                                     QStringLiteral("daily"));
        templateSourceCombo->addItem(QStringLiteral("备用/自定义"),
                                     QStringLiteral("other"));
        categoryRow->addWidget(new QLabel(QStringLiteral("类型:")));
        categoryRow->addWidget(templateTypeCombo);
        categoryRow->addSpacing(8);
        categoryRow->addWidget(new QLabel(QStringLiteral("开行:")));
        categoryRow->addWidget(templateStatusCombo);
        categoryRow->addSpacing(8);
        categoryRow->addWidget(new QLabel(QStringLiteral("编组:")));
        categoryRow->addWidget(templateFormationCombo);
        categoryRow->addSpacing(8);
        categoryRow->addWidget(new QLabel(QStringLiteral("来源:")));
        categoryRow->addWidget(templateSourceCombo);
        categoryRow->addStretch();
        templateCountLabel = new QLabel();
        templateCountLabel->setObjectName(QStringLiteral("muted"));
        categoryRow->addWidget(templateCountLabel);
        layout->addLayout(categoryRow);
        templateTable = makeTable(
            page, {"列车编号", "当前站", "状态", "运行路线（经停站）",
                   "出发", "预计到达", "编组", "乘客"});
        layout->addWidget(templateTable, 1);
        QHBoxLayout *buttons = new QHBoxLayout();
        QPushButton *newBtn = new QPushButton(
            QStringLiteral("创建列车"));
        newBtn->setObjectName(QStringLiteral("primary"));
        newBtn->setCursor(Qt::PointingHandCursor);
        QPushButton *runBtn = new QPushButton(
            QStringLiteral("选择路线发车"));
        runBtn->setObjectName(QStringLiteral("success"));
        runBtn->setCursor(Qt::PointingHandCursor);
        QPushButton *formationBtn = new QPushButton(
            QStringLiteral("设置编组"));
        formationBtn->setCursor(Qt::PointingHandCursor);
        formationBtn->setToolTip(
            QStringLiteral("发车前必须先完成编组：为列车选择模板编组或自定义编组"));
        QPushButton *routeBtn = new QPushButton(
            QStringLiteral("查看路线"));
        QPushButton *delBtn = new QPushButton(
            QStringLiteral("删除列车"));
        delBtn->setObjectName(QStringLiteral("danger"));
        QPushButton *seedBtn = new QPushButton(
            QStringLiteral("一键开行每日计划路线"));
        seedBtn->setObjectName(QStringLiteral("warn"));
        buttons->addWidget(newBtn);
        buttons->addWidget(formationBtn);
        buttons->addWidget(runBtn);
        buttons->addWidget(routeBtn);
        buttons->addWidget(delBtn);
        buttons->addSpacing(16);
        buttons->addWidget(seedBtn);
        buttons->addStretch();
        layout->addLayout(buttons);
        addScrollableTab(page, QStringLiteral("列车"), 720);
        connect(templateIdFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshTemplates(); });
        connect(templateStationFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshTemplates(); });
        connect(templateRouteFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshTemplates(); });
        connect(templateStatusFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshTemplates(); });
        connect(templateTypeCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshTemplates(); });
        connect(templateStatusCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshTemplates(); });
        connect(templateFormationCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshTemplates(); });
        connect(templateSourceCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshTemplates(); });
        connect(clearTemplateFilterBtn, &QPushButton::clicked, this,
                [this]() {
                    templateIdFilterEdit->clear();
                    templateStationFilterEdit->clear();
                    templateRouteFilterEdit->clear();
                    templateStatusFilterEdit->clear();
                    templateTypeCombo->blockSignals(true);
                    templateTypeCombo->setCurrentIndex(0);
                    templateTypeCombo->blockSignals(false);
                    templateStatusCombo->blockSignals(true);
                    templateStatusCombo->setCurrentIndex(0);
                    templateStatusCombo->blockSignals(false);
                    templateFormationCombo->blockSignals(true);
                    templateFormationCombo->setCurrentIndex(0);
                    templateFormationCombo->blockSignals(false);
                    templateSourceCombo->blockSignals(true);
                    templateSourceCombo->setCurrentIndex(0);
                    templateSourceCombo->blockSignals(false);
                    refreshTemplates();
                });
        connect(newBtn, &QPushButton::clicked, this,
                [this]() { createTemplate(); });
        connect(formationBtn, &QPushButton::clicked, this,
                [this]() { configureFormation(); });
        connect(runBtn, &QPushButton::clicked, this,
                [this]() { runTemplateOnRoute(); });
        connect(routeBtn, &QPushButton::clicked, this,
                [this]() { showTemplateRoute(); });
        connect(delBtn, &QPushButton::clicked, this,
                [this]() { deleteTemplate(); });
        connect(templateTable, &QTableWidget::cellDoubleClicked, this,
                [this](int, int) {
                    const Train *tpl = selectedTemplate();
                    if (tpl != nullptr &&
                        train_index_lookup(&state, tpl->id) != nullptr) {
                        showTemplateRoute();
                    } else {
                        runTemplateOnRoute();
                    }
                });
        connect(seedBtn, &QPushButton::clicked, this, [this]() {
            if (!date_can_edit(state.current_date, state.today)) {
                showMessage(QStringLiteral("当前日期只读，无法创建车次"), true);
                return;
            }
            if (QMessageBox::question(
                    this, QStringLiteral("一键开行每日计划路线"),
                    QStringLiteral("将按每日计划逐条路线调度列车：\n"
                                   "· 已开行路线自动跳过；\n"
                                   "· 优先使用路线默认编号的列车；\n"
                                   "· 若默认列车不在出发站或不存在，则从位于出发站的空闲列车中"
                                   "优先选择同字头（同编组类型）列车，再选择任意列车；\n"
                                   "· 出发站没有可用列车的路线计入“缺车”。\n\n"
                                   "是否继续？")) != QMessageBox::Yes) {
                return;
            }
            RailsysError error;
            int created = 0;
            int skipped = 0;
            int missing = 0;
            if (service_create_all_trains(&state, &created, &skipped,
                                          &missing, &error) != 0) {
                QMessageBox::warning(this, QStringLiteral("开行失败"),
                                     qs(error.message));
                return;
            }
            refreshAll();
            showMessage(
                QStringLiteral("已开行 %1 趟，跳过已开行路线 %2 条，缺车路线 %3 条")
                    .arg(created)
                    .arg(skipped)
                    .arg(missing));
            if (QMessageBox::information(
                    this, QStringLiteral("开行完成"),
                    QStringLiteral("新开行 %1 趟，跳过已开行路线 %2 条，"
                                   "缺少可用列车的路线 %3 条。\n"
                                   "是否切换到车次页查看？")
                        .arg(created)
                        .arg(skipped)
                        .arg(missing),
                    QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {
                tabs->setCurrentIndex(0);
            }
        });
    }

    // ---- 路线页 ----
    {
        QWidget *page = new QWidget();
        QVBoxLayout *layout = new QVBoxLayout(page);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(10);
        QHBoxLayout *filter = new QHBoxLayout();
        routeIdFilterEdit = new QLineEdit();
        routeNameFilterEdit = new QLineEdit();
        routeFromFilterEdit = new QLineEdit();
        routeToFilterEdit = new QLineEdit();
        routeStopsFilterEdit = new QLineEdit();
        routeIdFilterEdit->setPlaceholderText(
            QStringLiteral("路线编号筛选"));
        routeNameFilterEdit->setPlaceholderText(
            QStringLiteral("路线名称筛选"));
        routeFromFilterEdit->setPlaceholderText(
            QStringLiteral("起点筛选"));
        routeToFilterEdit->setPlaceholderText(
            QStringLiteral("终点筛选"));
        routeStopsFilterEdit->setPlaceholderText(
            QStringLiteral("经停站筛选"));
        routeIdFilterEdit->setClearButtonEnabled(true);
        routeNameFilterEdit->setClearButtonEnabled(true);
        routeFromFilterEdit->setClearButtonEnabled(true);
        routeToFilterEdit->setClearButtonEnabled(true);
        routeStopsFilterEdit->setClearButtonEnabled(true);
        QPushButton *clearRouteFilterBtn = new QPushButton(
            QStringLiteral("清空筛选"));
        clearRouteFilterBtn->setCursor(Qt::PointingHandCursor);
        filter->addWidget(routeIdFilterEdit);
        filter->addWidget(routeNameFilterEdit);
        filter->addWidget(routeFromFilterEdit);
        filter->addWidget(routeToFilterEdit);
        filter->addWidget(routeStopsFilterEdit);
        filter->addWidget(clearRouteFilterBtn);
        layout->addLayout(filter);

        QHBoxLayout *categoryRow = new QHBoxLayout();
        categoryRow->addWidget(new QLabel(QStringLiteral("筛选分类:")));
        routeFilterCombo = new QComboBox();
        routeFilterCombo->addItem(QStringLiteral("全部类型"),
                                  QStringLiteral("all"));
        routeFilterCombo->addItem(QStringLiteral("每日计划"),
                                  QStringLiteral("daily"));
        routeFilterCombo->addItem(QStringLiteral("非每日自定义"),
                                  QStringLiteral("custom"));
        routeStatusCombo = new QComboBox();
        routeStatusCombo->addItem(QStringLiteral("全部运行状态"),
                                  QStringLiteral("all"));
        routeStatusCombo->addItem(QStringLiteral("已开行"),
                                  QStringLiteral("used"));
        routeStatusCombo->addItem(QStringLiteral("未开行"),
                                  QStringLiteral("unused"));
        routeStatusCombo->addItem(QStringLiteral("空路线"),
                                  QStringLiteral("empty"));
        routeFromGradeCombo = new QComboBox();
        routeFromGradeCombo->addItem(QStringLiteral("全部起点等级"),
                                     QStringLiteral("all"));
        routeFromGradeCombo->addItem(QStringLiteral("特等站"),
                                     QStringLiteral("特等站"));
        routeFromGradeCombo->addItem(QStringLiteral("一等站"),
                                     QStringLiteral("一等站"));
        routeToGradeCombo = new QComboBox();
        routeToGradeCombo->addItem(QStringLiteral("全部终点等级"),
                                   QStringLiteral("all"));
        routeToGradeCombo->addItem(QStringLiteral("特等站"),
                                   QStringLiteral("特等站"));
        routeToGradeCombo->addItem(QStringLiteral("一等站"),
                                   QStringLiteral("一等站"));
        categoryRow->addWidget(new QLabel(QStringLiteral("类型:")));
        categoryRow->addWidget(routeFilterCombo);
        categoryRow->addSpacing(8);
        categoryRow->addWidget(new QLabel(QStringLiteral("状态:")));
        categoryRow->addWidget(routeStatusCombo);
        categoryRow->addSpacing(8);
        categoryRow->addWidget(new QLabel(QStringLiteral("起点:")));
        categoryRow->addWidget(routeFromGradeCombo);
        categoryRow->addSpacing(8);
        categoryRow->addWidget(new QLabel(QStringLiteral("终点:")));
        categoryRow->addWidget(routeToGradeCombo);
        categoryRow->addStretch();
        routeCountLabel = new QLabel();
        routeCountLabel->setObjectName(QStringLiteral("muted"));
        categoryRow->addWidget(routeCountLabel);
        layout->addLayout(categoryRow);
        routeTable = makeTable(
            page, {"路线编号", "路线名称", "类型", "起点", "终点",
                   "经停", "默认发车", "列车", "经停站"});
        layout->addWidget(routeTable, 1);
        QHBoxLayout *buttons = new QHBoxLayout();
        QPushButton *newRouteBtn = new QPushButton(
            QStringLiteral("新建路线"));
        newRouteBtn->setObjectName(QStringLiteral("primary"));
        newRouteBtn->setCursor(Qt::PointingHandCursor);
        QPushButton *dispatchBtn = new QPushButton(
            QStringLiteral("派车运行"));
        dispatchBtn->setObjectName(QStringLiteral("success"));
        dispatchBtn->setCursor(Qt::PointingHandCursor);
        QPushButton *viewRouteBtn = new QPushButton(
            QStringLiteral("查看路线"));
        QPushButton *delRouteBtn = new QPushButton(
            QStringLiteral("删除路线"));
        delRouteBtn->setObjectName(QStringLiteral("danger"));
        buttons->addWidget(newRouteBtn);
        buttons->addWidget(dispatchBtn);
        buttons->addWidget(viewRouteBtn);
        buttons->addWidget(delRouteBtn);
        buttons->addStretch();
        layout->addLayout(buttons);
        addScrollableTab(page, QStringLiteral("路线"), 700);
        connect(routeIdFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshRoutes(); });
        connect(routeNameFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshRoutes(); });
        connect(routeFromFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshRoutes(); });
        connect(routeToFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshRoutes(); });
        connect(routeStopsFilterEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshRoutes(); });
        connect(routeFilterCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshRoutes(); });
        connect(routeStatusCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshRoutes(); });
        connect(routeFromGradeCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshRoutes(); });
        connect(routeToGradeCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshRoutes(); });
        connect(clearRouteFilterBtn, &QPushButton::clicked, this,
                [this]() {
                    routeIdFilterEdit->clear();
                    routeNameFilterEdit->clear();
                    routeFromFilterEdit->clear();
                    routeToFilterEdit->clear();
                    routeStopsFilterEdit->clear();
                    routeFilterCombo->blockSignals(true);
                    routeFilterCombo->setCurrentIndex(0);
                    routeFilterCombo->blockSignals(false);
                    routeStatusCombo->blockSignals(true);
                    routeStatusCombo->setCurrentIndex(0);
                    routeStatusCombo->blockSignals(false);
                    routeFromGradeCombo->blockSignals(true);
                    routeFromGradeCombo->setCurrentIndex(0);
                    routeFromGradeCombo->blockSignals(false);
                    routeToGradeCombo->blockSignals(true);
                    routeToGradeCombo->setCurrentIndex(0);
                    routeToGradeCombo->blockSignals(false);
                    refreshRoutes();
                });
        connect(newRouteBtn, &QPushButton::clicked, this,
                [this]() { createRoute(); });
        connect(dispatchBtn, &QPushButton::clicked, this,
                [this]() { dispatchRoute(); });
        connect(viewRouteBtn, &QPushButton::clicked, this,
                [this]() { viewRoute(); });
        connect(delRouteBtn, &QPushButton::clicked, this,
                [this]() { deleteRoute(); });
        connect(routeTable, &QTableWidget::cellDoubleClicked, this,
                [this](int, int) { viewRoute(); });
    }

    // ---- 运行图页 ----
    {
        QWidget *page = new QWidget();
        QVBoxLayout *layout = new QVBoxLayout(page);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(10);
        QHBoxLayout *top = new QHBoxLayout();
        top->addWidget(new QLabel(QStringLiteral("线路区段:"), page));
        diagramLineCombo = new QComboBox(page);
        diagramLineCombo->setMinimumWidth(300);
        top->addWidget(diagramLineCombo);
        QPushButton *refreshDiagramBtn = new QPushButton(
            QStringLiteral("刷新运行图"), page);
        top->addWidget(refreshDiagramBtn);
        diagramInfo = new QLabel(page);
        diagramInfo->setObjectName(QStringLiteral("muted"));
        top->addSpacing(10);
        top->addWidget(diagramInfo, 1);
        layout->addLayout(top);
        QScrollArea *scroll = new QScrollArea(page);
        scroll->setWidgetResizable(true);
        diagram = new TrainDiagramWidget(scroll);
        scroll->setWidget(diagram);
        layout->addWidget(scroll, 1);
        QLabel *tip = new QLabel(
            QStringLiteral("运行图：横轴为 0:00–24:00（及次日 0:00–6:00），"
                           "纵轴为所选线路站序，每条斜线代表一趟列车的运行轨迹；"
                           "鼠标悬停查看车次与状态，点击运行线打开路线详情。"
                           "红虚线为当前时刻，特等站橙色加粗、一等站蓝色加粗。"),
            page);
        tip->setObjectName(QStringLiteral("muted"));
        tip->setWordWrap(true);
        layout->addWidget(tip);
        addScrollableTab(page, QStringLiteral("运行图"), 650);
        connect(diagramLineCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshDiagram(); });
        connect(refreshDiagramBtn, &QPushButton::clicked, this,
                [this]() { refreshDiagram(); });
        diagram->setOnTrainClicked([this](const Train *clicked) {
            if (clicked == nullptr) {
                return;
            }
            const Train *train =
                train_index_lookup(&state, clicked->id);

            if (train != nullptr) {
                RouteDialog dialog(this, &state, train);
                dialog.exec();
                refreshDiagram();
            }
        });
    }

    // ---- 站点页 ----
    {
        QWidget *page = new QWidget();
        QVBoxLayout *layout = new QVBoxLayout(page);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(10);
        stationSearchEdit = new QLineEdit();
        stationSearchEdit->setClearButtonEnabled(true);
        stationSearchEdit->setPlaceholderText(
            QStringLiteral("筛选站点或城市"));
        layout->addWidget(stationSearchEdit);
        stationTable = makeTable(page, {"站点", "城市", "等级", "可作端点"});
        layout->addWidget(stationTable, 1);
        addScrollableTab(page, QStringLiteral("站点"), 680);
        connect(stationSearchEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshStations(); });
    }

    // ---- 编组页 ----
    {
        QWidget *page = new QWidget();
        QHBoxLayout *layout = new QHBoxLayout(page);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(14);
        QVBoxLayout *left = new QVBoxLayout();
        left->setSpacing(8);
        QLabel *groupTitle = new QLabel(QStringLiteral("编组列表"), page);
        groupTitle->setObjectName(QStringLiteral("cardTitle"));
        left->addWidget(groupTitle);
        groupSearchEdit = new QLineEdit();
        groupSearchEdit->setClearButtonEnabled(true);
        groupSearchEdit->setPlaceholderText(QStringLiteral("按车次筛选编组"));
        left->addWidget(groupSearchEdit);
        groupTable = makeTable(page, {"车次", "节数"});
        left->addWidget(groupTable, 1);
        QHBoxLayout *groupButtons = new QHBoxLayout();
        QPushButton *newBtn = new QPushButton(QStringLiteral("新建编组"));
        newBtn->setObjectName(QStringLiteral("primary"));
        QPushButton *addBtn = new QPushButton(QStringLiteral("入栈车厢"));
        QPushButton *popBtn = new QPushButton(QStringLiteral("出栈"));
        groupButtons->addWidget(newBtn);
        groupButtons->addWidget(addBtn);
        groupButtons->addWidget(popBtn);
        left->addLayout(groupButtons);
        layout->addLayout(left, 1);

        QVBoxLayout *right = new QVBoxLayout();
        right->setSpacing(8);
        QLabel *coachTitle = new QLabel(QStringLiteral("车厢列表"), page);
        coachTitle->setObjectName(QStringLiteral("cardTitle"));
        right->addWidget(coachTitle);
        coachTable = makeTable(page, {"车厢", "类型", "座位", "已占"});
        right->addWidget(coachTable, 1);
        QHBoxLayout *coachButtons = new QHBoxLayout();
        QPushButton *typeBtn = new QPushButton(QStringLiteral("改类型"));
        QPushButton *clearBtn = new QPushButton(QStringLiteral("清空座席"));
        clearBtn->setObjectName(QStringLiteral("danger"));
        QPushButton *seatBtn = new QPushButton(QStringLiteral("查看座席图"));
        coachButtons->addWidget(typeBtn);
        coachButtons->addWidget(clearBtn);
        coachButtons->addWidget(seatBtn);
        right->addLayout(coachButtons);
        layout->addLayout(right, 1);

        addScrollableTab(page, QStringLiteral("编组"), 700);
        connect(groupSearchEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshGroups(); });
        connect(groupTable, &QTableWidget::currentCellChanged, this,
                [this](int row, int, int, int) {
                    if (row >= 0 && row < groupIndices.size()) {
                        currentGroupIndex = groupIndices[row];
                    } else {
                        currentGroupIndex = -1;
                    }
                    refreshCoaches();
                });
        connect(newBtn, &QPushButton::clicked, this,
                [this]() { createGroup(); });
        connect(addBtn, &QPushButton::clicked, this,
                [this]() { addCoach(); });
        connect(popBtn, &QPushButton::clicked, this,
                [this]() { popCoach(); });
        connect(typeBtn, &QPushButton::clicked, this,
                [this]() { changeCoachType(); });
        connect(clearBtn, &QPushButton::clicked, this,
                [this]() { clearCoachSeats(); });
        connect(seatBtn, &QPushButton::clicked, this,
                [this]() { showSeatMap(); });
        connect(coachTable, &QTableWidget::cellDoubleClicked, this,
                [this](int, int) { showSeatMap(); });
    }

    // ---- 乘客页 ----
    {
        QWidget *page = new QWidget();
        QVBoxLayout *layout = new QVBoxLayout(page);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(10);
        QHBoxLayout *top = new QHBoxLayout();
        top->addWidget(new QLabel(QStringLiteral("筛选列车:")));
        passengerSearchEdit = new QLineEdit();
        passengerSearchEdit->setClearButtonEnabled(true);
        passengerSearchEdit->setPlaceholderText(
            QStringLiteral("输入车次 / 起点 / 终点筛选"));
        passengerSearchEdit->setMaximumWidth(240);
        top->addWidget(passengerSearchEdit);
        top->addWidget(new QLabel(QStringLiteral("选择车次:")));
        passengerGroupCombo = new QComboBox();
        passengerGroupCombo->setMinimumWidth(260);
        top->addWidget(passengerGroupCombo);
        top->addStretch();
        layout->addLayout(top);
        passengerTable = makeTable(page, {"姓名", "身份证号码", "手机号码",
                                          "电子邮箱", "车厢", "座位",
                                          "上车站", "下车站"});
        layout->addWidget(passengerTable, 1);
        addScrollableTab(page, QStringLiteral("乘客"), 680);
        connect(passengerGroupCombo,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshPassengers(); });
        connect(passengerSearchEdit, &QLineEdit::textChanged, this,
                [this](const QString &) { refreshPassengers(); });
    }

    setCentralWidget(central);

    QString today;
    char todayBuf[DATE_TEXT];
    if (date_today(todayBuf) == 0) {
        today = qs(todayBuf);
    }
    reloadDate(today);
}

AdminWindow::~AdminWindow()
{
    railsys_state_destroy(&state);
}

void AdminWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event != nullptr && event->type() == QEvent::WindowActivate &&
        loaded && !updatingDate) {
        reloadDate(currentDate);
    }
}

void AdminWindow::reloadDate(const QString &date)
{
    RailsysError error;
    std::string d = date.toStdString();
    int rc;

    if (!loaded) {
        rc = railsys_state_load_date(&state, d.c_str(), &error);
        if (rc == 0) {
            loaded = true;
        }
    } else if (d == currentDate.toStdString()) {
        railsys_state_destroy(&state);
        railsys_state_init(&state);
        rc = railsys_state_load_date(&state, d.c_str(), &error);
        loaded = (rc == 0);
    } else {
        rc = railsys_state_switch_date(&state, d.c_str(), &error);
    }
    if (rc != 0) {
        showMessage(qs(error.message), true);
        return;
    }
    currentDate = date;
    if (dateEdit != nullptr) {
        updatingDate = true;
        dateEdit->setDate(QDate::fromString(date,
                                            QStringLiteral("yyyy-MM-dd")));
        updatingDate = false;
    }
    refreshAll();
}

void AdminWindow::changeDate(int days)
{
    char buf[DATE_TEXT];
    RailsysError error;

    if (date_add_days(currentDate.toUtf8().constData(), days, buf) != 0) {
        showMessage(QStringLiteral("日期计算失败"), true);
        return;
    }
    char today[DATE_TEXT];
    date_today(today);
    if (!date_can_view(buf, today)) {
        showMessage(QStringLiteral("超出可查看日期范围（今天-7 ~ 今天+15）"),
                    true);
        return;
    }
    reloadDate(qs(buf));
}

void AdminWindow::goToday()
{
    char today[DATE_TEXT];
    if (date_today(today) == 0) {
        reloadDate(qs(today));
    }
}

void AdminWindow::refreshAll()
{
    if (!loaded) {
        return;
    }
    refreshHeader();
    refreshTrains();
    refreshTemplates();
    refreshRoutes();
    refreshDiagram();
    refreshStations();
    refreshGroups();
    refreshPassengers();
}

void AdminWindow::refreshHeader()
{
    bool editable = date_can_edit(state.current_date, state.today) != 0;

    if (dateEdit != nullptr) {
        updatingDate = true;
        dateEdit->setDate(QDate::fromString(qs(state.current_date),
                                            QStringLiteral("yyyy-MM-dd")));
        updatingDate = false;
    }
    if (heroSub != nullptr) {
        int plan_day = date_plan_day(state.current_date);

        heroSub->setText(
            QStringLiteral("%1 · %2 · %3")
                .arg(editable ? QStringLiteral("可编辑日期")
                              : QStringLiteral("只读日期（历史记录）"))
                .arg(plan_day == 1 ? QStringLiteral("B日")
                                   : QStringLiteral("A日"))
                .arg(qs(state.today)));
    }
    if (summaryLabel != nullptr) {
        summaryLabel->setText(
            QStringLiteral("车次 %1  ·  路线 %2  ·  编组 %3  ·  站点 %4")
                .arg(state.trains.length)
                .arg(state.routes.length)
                .arg(state.group_count)
                .arg(state.stations.length));
    }
}

const Train *AdminWindow::selectedTrain() const
{
    int row = trainTable->currentRow();
    if (row < 0 || row >= trainIndices.size()) {
        return nullptr;
    }
    return &state.trains.data[trainIndices[row]];
}

const Train *AdminWindow::selectedTemplate() const
{
    int row = templateTable->currentRow();
    if (row < 0 || row >= templateIndices.size()) {
        return nullptr;
    }
    return &state.templates.data[templateIndices[row]];
}

const Group *AdminWindow::selectedGroup() const
{
    if (currentGroupIndex < 0 || currentGroupIndex >= state.group_count) {
        return nullptr;
    }
    return &state.groups[currentGroupIndex];
}

const Coach *AdminWindow::selectedCoach() const
{
    const Group *group = selectedGroup();
    int row = coachTable->currentRow();
    if (group == nullptr || row < 0) {
        return nullptr;
    }
    const Coach *coach = group->head;
    int i = 0;
    while (coach != nullptr && i < row) {
        coach = coach->next;
        ++i;
    }
    return coach;
}

const Passenger *AdminWindow::selectedPassenger() const
{
    return nullptr;
}

void AdminWindow::refreshTrains()
{
    QString from = trainFromEdit->text().trimmed();
    QString to = trainToEdit->text().trimmed();
    QString id = trainIdEdit->text().trimmed();
    std::vector<int> rows;

    for (int i = 0; i < state.trains.length; ++i) {
        const Train *t = &state.trains.data[i];
        if (!from.isEmpty() &&
            !qs(t->from).contains(from, Qt::CaseInsensitive)) {
            continue;
        }
        if (!to.isEmpty() &&
            !qs(t->to).contains(to, Qt::CaseInsensitive)) {
            continue;
        }
        if (!id.isEmpty() &&
            !qs(t->id).contains(id, Qt::CaseInsensitive)) {
            continue;
        }
        rows.push_back(i);
    }
    std::stable_sort(rows.begin(), rows.end(), [this](int a, int b) {
        return strcmp(state.trains.data[a].depart,
                      state.trains.data[b].depart) < 0;
    });
    trainIndices.clear();
    trainTable->setRowCount(rows.size());
    for (int r = 0; r < (int)rows.size(); ++r) {
        int idx = rows[r];
        const Train *t = &state.trains.data[idx];
        TrainSeatStats stats;
        int st;
        QString stateText;
        QColor bg;
        bool cross;
        char liveStation[32];

        trainIndices.push_back(idx);
        service_train_seat_stats(&state, t->id, &stats);
        st = service_train_live_status(&state, t, liveStation);
        stateText = st == 2 ? QStringLiteral("已到达")
                            : st == 1 ? QStringLiteral("运行中")
                                      : QStringLiteral("未发车");
        cross = trainIsCrossDay(t);
        if (st == 2) {
            bg = QColor("#ede7f6");
        } else if (st == 1) {
            bg = QColor("#e8f5e9");
        }
        trainTable->setItem(r, 0, readOnlyItem(qs(t->id)));
        trainTable->setItem(r, 1, readOnlyItem(qs(t->from)));
        trainTable->setItem(r, 2, readOnlyItem(qs(t->to)));
        trainTable->setItem(r, 3, readOnlyItem(qs(t->depart)));
        QTableWidgetItem *arriveItem = readOnlyItem(qs(t->arrive));
        if (cross && st != 2) {
            arriveItem->setForeground(QColor("#ef6c00"));
            arriveItem->setFont(QFont("", -1, QFont::Bold));
        }
        trainTable->setItem(r, 4, arriveItem);
        trainTable->setItem(r, 5, readOnlyItem(qs(liveStation)));
        trainTable->setItem(r, 6, readOnlyItem(QString::number(stats.total)));
        trainTable->setItem(r, 7,
                            readOnlyItem(QString::number(stats.occupied)));
        trainTable->setItem(r, 8, readOnlyItem(QString::number(stats.free)));
        trainTable->setItem(r, 9, readOnlyItem(stateText));
        if (bg.isValid()) {
            for (int c = 0; c < 10; ++c) {
                trainTable->item(r, c)->setBackground(bg);
            }
        }
    }
    trainTable->resizeColumnsToContents();
}

void AdminWindow::refreshTemplates()
{
    QString idFilter = templateIdFilterEdit->text().trimmed();
    QString stationFilter =
        templateStationFilterEdit->text().trimmed();
    QString routeFilter = templateRouteFilterEdit->text().trimmed();
    QString statusFilterText =
        templateStatusFilterEdit->text().trimmed();
    QString typeFilter =
        templateTypeCombo != nullptr
            ? templateTypeCombo->currentData().toString()
            : QString();
    QString statusFilter =
        templateStatusCombo != nullptr
            ? templateStatusCombo->currentData().toString()
            : QStringLiteral("all");
    QString formationFilter =
        templateFormationCombo != nullptr
            ? templateFormationCombo->currentData().toString()
            : QStringLiteral("all");
    QString sourceFilter =
        templateSourceCombo != nullptr
            ? templateSourceCombo->currentData().toString()
            : QStringLiteral("all");
    int shownCount = 0;
    std::vector<int> rows;

    templateIndices.clear();
    templateTable->setRowCount(0);
    for (int i = 0; i < state.templates.length; ++i) {
        const Train *t = &state.templates.data[i];
        const Train *created =
            train_index_lookup(&state, t->id);
        const DailyPlanService *plan = nullptr;
        QString routeFull;
        QString routeShort;
        QString current;
        QString statusText;
        QString depart;
        QString arrive;
        QString coachesText = QStringLiteral("未编组");
        QString paxText = QStringLiteral("—");
        int statusCode = -1;
        QColor bg;

        for (int p = 0; p < state.daily_plan.length; ++p) {
            char expected_id[16];

            if (daily_plan_expected_train(&state, p, state.current_date,
                                          expected_id) == 0 &&
                strcmp(expected_id, t->id) == 0) {
                plan = &state.daily_plan.data[p];
                break;
            }
        }
        if (plan == nullptr) {
            for (int p = 0; p < state.daily_plan.length; ++p) {
                if (strcmp(state.daily_plan.data[p].id, t->id) == 0) {
                    plan = &state.daily_plan.data[p];
                    break;
                }
            }
        }
        if (created != nullptr) {
            char live[32];

            statusCode = service_train_live_status(&state, created, live);
            current = qs(live);
            statusText = statusCode == 2 ? QStringLiteral("已到达")
                                          : statusCode == 1
                                                ? QStringLiteral("运行中")
                                                : QStringLiteral("未发车");
            depart = qs(created->depart);
            arrive = qs(created->arrive);
            if (strcmp(created->arrive, created->depart) < 0) {
                arrive = QStringLiteral("次日 ") + arrive;
            }
            if (created->stop_count > 0) {
                QStringList parts;

                for (int k = 0; k < created->stop_count; ++k) {
                    parts << qs(created->stop_station[k]);
                }
                routeFull = parts.join(QStringLiteral(" → "));
                if (parts.size() <= 4) {
                    routeShort = routeFull;
                } else {
                    routeShort =
                        QStringLiteral("%1 → %2 → %3 → … → %4（%5站）")
                            .arg(parts[0], parts[1], parts[2],
                                 parts.last())
                            .arg(parts.size());
                }
            } else {
                routeFull = QStringLiteral("%1 → %2")
                                .arg(qs(created->from), qs(created->to));
                routeShort = routeFull;
            }
            Group *g = group_find(state.groups, state.group_count,
                                  t->id);

            if (g != nullptr) {
                int count = 0;

                for (const Coach *c = g->head; c != nullptr;
                     c = c->next) {
                    ++count;
                }
                TrainSeatStats stats;

                memset(&stats, 0, sizeof(stats));
                service_train_seat_stats(&state, t->id, &stats);
                if (count > 0) {
                    coachesText = QStringLiteral("%1节 / %2座")
                                      .arg(count)
                                      .arg(stats.total);
                }
            }
            {
                int pax = 0;

                for (int k = 0; k < state.passengers.length; ++k) {
                    if (strcmp(state.passengers.data[k].train_id, t->id) ==
                        0) {
                        ++pax;
                    }
                }
                paxText = QString::number(pax);
            }
            if (statusCode == 1) {
                bg = QColor("#e8f5e9");
            } else if (statusCode == 2) {
                bg = QColor("#ede7f6");
            } else {
                bg = QColor("#fff8e1");
            }
        } else {
            char effective_station[32];

            if (daily_template_station(&state, t->id,
                                       state.current_date,
                                       effective_station) == 0) {
                current = qs(effective_station);
            } else {
                current = qs(t->current_station);
            }
            statusText = QStringLiteral("未开行");
            if (plan != nullptr) {
                QStringList parts;

                for (int k = 0; k < plan->stop_count; ++k) {
                    parts << qs(plan->stops[k]);
                }
                if (parts.isEmpty()) {
                    parts << qs(plan->from) << qs(plan->to);
                }
                routeFull = parts.join(QStringLiteral(" → "));
                if (parts.size() <= 4) {
                    routeShort = routeFull;
                } else {
                    routeShort =
                        QStringLiteral("%1 → %2 → %3 → … → %4（%5站，默认路线）")
                            .arg(parts[0], parts[1], parts[2],
                                 parts.last())
                            .arg(parts.size());
                }
                depart = qs(plan->depart);
                arrive = QStringLiteral("—");
            } else {
                routeFull = QStringLiteral("未选择路线");
                routeShort = QStringLiteral("未选择路线");
                depart = QStringLiteral("—");
                arrive = QStringLiteral("—");
            }
            Group *g = group_find(state.groups, state.group_count,
                                  t->id);

            if (g != nullptr) {
                int count = 0;

                for (const Coach *c = g->head; c != nullptr;
                     c = c->next) {
                    ++count;
                }
                if (count > 0) {
                    coachesText = QStringLiteral("%1节").arg(count);
                }
            }
        }
        if (!typeFilter.isEmpty() && t->id[0] != typeFilter[0]) {
            continue;
        }
        if (statusFilter == QStringLiteral("not_opened")) {
            if (created != nullptr) {
                continue;
            }
        } else if (statusFilter == QStringLiteral("not_departed")) {
            if (created == nullptr || statusCode != 0) {
                continue;
            }
        } else if (statusFilter == QStringLiteral("running")) {
            if (created == nullptr || statusCode != 1) {
                continue;
            }
        } else if (statusFilter == QStringLiteral("arrived")) {
            if (created == nullptr || statusCode != 2) {
                continue;
            }
        }
        {
            bool hasFormation = trainHasFormation(&state, t->id);

            if (formationFilter == QStringLiteral("formed") &&
                !hasFormation) {
                continue;
            }
            if (formationFilter == QStringLiteral("unformed") &&
                hasFormation) {
                continue;
            }
        }
        if (sourceFilter == QStringLiteral("daily") && plan == nullptr) {
            continue;
        }
        if (sourceFilter == QStringLiteral("other") && plan != nullptr) {
            continue;
        }
        if (!idFilter.isEmpty() &&
            !qs(t->id).contains(idFilter, Qt::CaseInsensitive)) {
            continue;
        }
        if (!stationFilter.isEmpty() &&
            !current.contains(stationFilter, Qt::CaseInsensitive)) {
            continue;
        }
        if (!routeFilter.isEmpty() &&
            !routeFull.contains(routeFilter, Qt::CaseInsensitive) &&
            !routeShort.contains(routeFilter, Qt::CaseInsensitive)) {
            continue;
        }
        if (!statusFilterText.isEmpty() &&
            !statusText.contains(statusFilterText,
                                 Qt::CaseInsensitive)) {
            continue;
        }
        rows.push_back(i);
        ++shownCount;
        int r = templateTable->rowCount();

        templateTable->insertRow(r);
        templateIndices.push_back(i);
        templateTable->setItem(r, 0, readOnlyItem(qs(t->id)));
        templateTable->setItem(r, 1, readOnlyItem(current));
        templateTable->setItem(r, 2, readOnlyItem(statusText));
        QTableWidgetItem *routeItem = readOnlyItem(routeShort);
        routeItem->setToolTip(routeFull);
        templateTable->setItem(r, 3, routeItem);
        templateTable->setItem(r, 4, readOnlyItem(depart));
        templateTable->setItem(r, 5, readOnlyItem(arrive));
        templateTable->setItem(r, 6, readOnlyItem(coachesText));
        templateTable->setItem(r, 7, readOnlyItem(paxText));
        if (bg.isValid()) {
            for (int c = 0; c < 8; ++c) {
                templateTable->item(r, c)->setBackground(bg);
            }
        }
        if (statusCode == 1 || (created != nullptr && statusCode == 1)) {
            templateTable->item(r, 2)->setForeground(QColor("#2e7d32"));
            QFont bold = templateTable->item(r, 2)->font();

            bold.setBold(true);
            templateTable->item(r, 2)->setFont(bold);
        } else if (statusCode == 2) {
            templateTable->item(r, 2)->setForeground(QColor("#6a1b9a"));
        } else if (created == nullptr) {
            templateTable->item(r, 2)->setForeground(QColor("#78909c"));
        }
    }
    templateTable->resizeColumnsToContents();
    templateTable->setColumnWidth(3, 430);
    if (templateCountLabel != nullptr) {
        templateCountLabel->setText(
            QStringLiteral("筛选结果：%1 / %2 列")
                .arg(shownCount)
                .arg(state.templates.length));
    }
}


void AdminWindow::createTemplate()
{
    CreateTemplateDialog dialog(this, &state);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString id = dialog.createdId();
    QString station;

    for (int i = 0; i < state.templates.length; ++i) {
        if (qs(state.templates.data[i].id) == id) {
            station = qs(state.templates.data[i].current_station);
            break;
        }
    }
    refreshAll();
    for (int r = 0; r < templateIndices.size(); ++r) {
        if (qs(state.templates.data[templateIndices[r]].id) == id) {
            templateTable->selectRow(r);
            break;
        }
    }
    showMessage(QStringLiteral("已创建列车 %1（当前站 %2）")
                    .arg(id, station));
    if (QMessageBox::question(
            this, QStringLiteral("创建成功"),
            QStringLiteral("列车 %1 已创建，当前站 %2。\n是否立即为它选择路线发车？")
                .arg(id, station)) == QMessageBox::Yes) {
        RoutePickDialog dialog(this, &state, id, station);

        if (dialog.exec() == QDialog::Accepted && dialog.created) {
            refreshAll();
            const Train *created =
                train_index_lookup(&state, id.toUtf8().constData());

            if (created != nullptr) {
                showMessage(
                    QStringLiteral("列车 %1 已发车：%2 → %3，出发 %4，预计到达 %5")
                        .arg(qs(created->id), qs(created->from),
                             qs(created->to), qs(created->depart),
                             qs(created->arrive)));
            }
        }
    }
}

void AdminWindow::runTemplateOnRoute()
{
    const Train *tpl = selectedTemplate();

    if (tpl == nullptr) {
        showMessage(QStringLiteral("请先在列表中选择一辆列车"), true);
        return;
    }
    if (!date_can_edit(state.current_date, state.today)) {
        showMessage(QStringLiteral("当前日期只读，无法发车"), true);
        return;
    }
    if (train_index_lookup(&state, tpl->id) != nullptr) {
        showMessage(QStringLiteral("列车 %1 今日已开行")
                        .arg(qs(tpl->id)),
                    true);
        return;
    }
    std::string trainId = tpl->id;
    char effective_station[32];

    if (daily_template_station(&state, tpl->id, state.current_date,
                               effective_station) != 0) {
        snprintf(effective_station, sizeof(effective_station), "%s",
                 tpl->current_station);
    }
    std::string currentStation = effective_station ? effective_station : "";
    if (!trainHasFormation(&state, trainId.c_str())) {
        if (QMessageBox::question(
                this, QStringLiteral("尚未编组"),
                QStringLiteral("列车 %1 尚未编组。\n按运营规则需先完成编组后才能发车，"
                               "是否立即设置编组？")
                    .arg(qs(trainId.c_str()))) != QMessageBox::Yes) {
            return;
        }
        if (!setupFormationForTrain(qs(trainId.c_str()))) {
            return;
        }
        refreshAll();
    }
    RoutePickDialog dialog(this, &state, qs(trainId.c_str()),
                           qs(currentStation.c_str()));
    if (dialog.exec() == QDialog::Accepted && dialog.created) {
        refreshAll();
        const Train *created =
            train_index_lookup(&state, trainId.c_str());

        if (created != nullptr) {
            showMessage(
                QStringLiteral("列车 %1 已发车：%2 → %3，出发 %4，预计到达 %5")
                    .arg(qs(created->id), qs(created->from),
                         qs(created->to), qs(created->depart),
                         qs(created->arrive)));
        }
    }
}

void AdminWindow::deleteTemplate()
{
    const Train *tpl = selectedTemplate();

    if (tpl == nullptr) {
        showMessage(QStringLiteral("请先选择一辆列车"), true);
        return;
    }
    std::string id = tpl->id;
    bool hasTrain = train_index_lookup(&state, tpl->id) != nullptr;
    QString text =
        hasTrain
            ? QStringLiteral("列车 %1 今日已开行，删除将同时删除今日车次、"
                             "该车次乘客与座席记录。\n确认删除？")
                  .arg(qs(id.c_str()))
            : QStringLiteral("确认删除列车 %1？").arg(qs(id.c_str()));
    if (QMessageBox::question(this, QStringLiteral("删除列车"), text) !=
        QMessageBox::Yes) {
        return;
    }
    RailsysError error;

    if (service_template_del(&state, id.c_str(), &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("删除失败"),
                             qs(error.message));
        return;
    }
    refreshAll();
    showMessage(QStringLiteral("已删除列车 %1").arg(qs(id.c_str())));
}

void AdminWindow::showTemplateRoute()
{
    const Train *tpl = selectedTemplate();

    if (tpl == nullptr) {
        showMessage(QStringLiteral("请先选择一辆列车"), true);
        return;
    }
    const Train *created =
        train_index_lookup(&state, tpl->id);

    if (created != nullptr) {
        RouteDialog dialog(this, &state, created);
        dialog.exec();
        return;
    }
    for (int p = 0; p < state.daily_plan.length; ++p) {
        const DailyPlanService *plan = &state.daily_plan.data[p];

        if (strcmp(plan->id, tpl->id) != 0) {
            continue;
        }
        Train temp;
        const char *stops[MAX_ROUTE_STOPS];
        RailsysError error;
        int k;

        memset(&temp, 0, sizeof(temp));
        snprintf(temp.id, sizeof(temp.id), "%s", tpl->id);
        snprintf(temp.from, sizeof(temp.from), "%s", plan->from);
        snprintf(temp.to, sizeof(temp.to), "%s", plan->to);
        snprintf(temp.depart, sizeof(temp.depart), "%s", plan->depart);
        snprintf(temp.current_station, sizeof(temp.current_station),
                 "%s", plan->from);
        if (plan->stop_count > 0) {
            for (k = 0; k < plan->stop_count; ++k) {
                stops[k] = plan->stops[k];
            }
            railsys_error_clear(&error);
            if (route_plan_explicit(&state, &temp, stops,
                                    plan->stop_count, &error) != 0) {
                showMessage(qs(error.message), true);
                return;
            }
        }
        RouteDialog dialog(this, &state, &temp);
        dialog.exec();
        return;
    }
    QMessageBox::information(
        this, QStringLiteral("查看路线"),
        QStringLiteral("列车 %1 尚未选择运行路线，请点击“选择路线发车”。")
            .arg(qs(tpl->id)));
}

void AdminWindow::refreshRoutes()
{
    if (routeTable == nullptr || routeIdFilterEdit == nullptr ||
        routeFilterCombo == nullptr) {
        return;
    }
    QString idFilter = routeIdFilterEdit->text().trimmed();
    QString nameFilter = routeNameFilterEdit->text().trimmed();
    QString fromFilter = routeFromFilterEdit->text().trimmed();
    QString toFilter = routeToFilterEdit->text().trimmed();
    QString stopsFilter = routeStopsFilterEdit->text().trimmed();
    QString typeFilter = routeFilterCombo->currentData().toString();
    QString statusFilter =
        routeStatusCombo != nullptr
            ? routeStatusCombo->currentData().toString()
            : QStringLiteral("all");
    QString fromGradeFilter =
        routeFromGradeCombo != nullptr
            ? routeFromGradeCombo->currentData().toString()
            : QStringLiteral("all");
    QString toGradeFilter =
        routeToGradeCombo != nullptr
            ? routeToGradeCombo->currentData().toString()
            : QStringLiteral("all");
    int keepRow = routeTable->currentRow();
    int keepIdx = -1;
    int shownCount = 0;

    if (keepRow >= 0 && keepRow < routeIndices.size()) {
        keepIdx = routeIndices[keepRow];
    }
    routeIndices.clear();
    routeTable->setRowCount(0);
    for (int i = 0; i < state.routes.length; ++i) {
        const RouteDef *route = &state.routes.data[i];
        QStringList stops;
        QString stopsJoined;
        QStringList trainIds;
        QString usedText;
        QString typeText;
        QColor bg;

        if (typeFilter == QStringLiteral("daily") &&
            route->is_daily == 0) {
            continue;
        }
        if (typeFilter == QStringLiteral("custom") &&
            route->is_daily != 0) {
            continue;
        }
        if (fromGradeFilter != QStringLiteral("all") &&
            stationGrade(&state, route->from) != fromGradeFilter) {
            continue;
        }
        if (toGradeFilter != QStringLiteral("all") &&
            stationGrade(&state, route->to) != toGradeFilter) {
            continue;
        }
        for (int k = 0; k < route->stop_count; ++k) {
            stops << qs(route->stops[k]);
        }
        stopsJoined = stops.join(QStringLiteral(" → "));
        if (stopsJoined.isEmpty()) {
            stopsJoined = QStringLiteral("%1 → %2")
                              .arg(qs(route->from), qs(route->to));
        }
        if (!idFilter.isEmpty() &&
            !qs(route->id).contains(idFilter, Qt::CaseInsensitive)) {
            continue;
        }
        if (!nameFilter.isEmpty() &&
            !qs(route->name).contains(nameFilter, Qt::CaseInsensitive)) {
            continue;
        }
        if (!fromFilter.isEmpty() &&
            !qs(route->from).contains(fromFilter, Qt::CaseInsensitive)) {
            continue;
        }
        if (!toFilter.isEmpty() &&
            !qs(route->to).contains(toFilter, Qt::CaseInsensitive)) {
            continue;
        }
        if (!stopsFilter.isEmpty() &&
            !stopsJoined.contains(stopsFilter, Qt::CaseInsensitive)) {
            continue;
        }
        for (int t = 0; t < state.trains.length; ++t) {
            const Train *train = &state.trains.data[t];
            bool same = train->stop_count == route->stop_count;

            if (same && route->stop_count == 0) {
                same = strcmp(train->from, route->from) == 0 &&
                       strcmp(train->to, route->to) == 0;
            }
            for (int k = 0; same && k < route->stop_count; ++k) {
                if (strcmp(train->stop_station[k], route->stops[k]) !=
                    0) {
                    same = false;
                }
            }
            if (same) {
                trainIds << qs(train->id);
            }
        }
        typeText = route->is_daily ? QStringLiteral("每日计划")
                                   : QStringLiteral("非每日计划");
        if (route->is_daily == 0 && trainIds.isEmpty()) {
            usedText = QStringLiteral("空路线（未添加列车）");
            bg = QColor("#fff7ed");
        } else if (trainIds.isEmpty()) {
            usedText = QStringLiteral("未开行");
            bg = QColor("#f8fafc");
        } else {
            usedText = QStringLiteral("%1 趟").arg(trainIds.size());
            if (route->is_daily == 0) {
                bg = QColor("#f0fdf4");
            }
        }
        if (statusFilter == QStringLiteral("used") &&
            trainIds.isEmpty()) {
            continue;
        }
        if (statusFilter == QStringLiteral("unused")) {
            if (route->is_daily == 0 || !trainIds.isEmpty()) {
                continue;
            }
        }
        if (statusFilter == QStringLiteral("empty")) {
            if (route->is_daily != 0 || !trainIds.isEmpty()) {
                continue;
            }
        }
        int r = routeTable->rowCount();

        ++shownCount;

        routeTable->insertRow(r);
        routeIndices.push_back(i);
        routeTable->setItem(r, 0, readOnlyItem(qs(route->id)));
        routeTable->setItem(r, 1, readOnlyItem(qs(route->name)));
        QTableWidgetItem *typeItem = readOnlyItem(typeText);

        if (route->is_daily == 0) {
            typeItem->setForeground(QColor("#b45309"));
        }
        routeTable->setItem(r, 2, typeItem);
        routeTable->setItem(r, 3, readOnlyItem(qs(route->from)));
        routeTable->setItem(r, 4, readOnlyItem(qs(route->to)));
        routeTable->setItem(r, 5, readOnlyItem(QString::number(route->stop_count)));
        routeTable->setItem(r, 6, readOnlyItem(qs(route->depart)));
        QTableWidgetItem *usedItem = readOnlyItem(usedText);

        if (!trainIds.isEmpty()) {
            usedItem->setToolTip(
                QStringLiteral("今日运行列车：%1")
                    .arg(trainIds.join(QStringLiteral("、"))));
            usedItem->setForeground(QColor("#15803d"));
        } else if (route->is_daily == 0) {
            usedItem->setForeground(QColor("#c2410c"));
            usedItem->setToolTip(
                QStringLiteral("该路线未添加列车，可在“派车运行”中选择或新建列车"));
        } else {
            usedItem->setForeground(QColor("#94a3b8"));
        }
        routeTable->setItem(r, 7, usedItem);
        QTableWidgetItem *stopsItem = readOnlyItem(stopsJoined);

        stopsItem->setToolTip(stopsJoined);
        routeTable->setItem(r, 8, stopsItem);
        if (bg.isValid()) {
            for (int c = 0; c < 9; ++c) {
                routeTable->item(r, c)->setBackground(bg);
            }
        }
    }
    routeTable->resizeColumnsToContents();
    routeTable->setColumnWidth(8, 360);
    if (routeCountLabel != nullptr) {
        routeCountLabel->setText(
            QStringLiteral("筛选结果：%1 / %2 条")
                .arg(shownCount)
                .arg(state.routes.length));
    }
    for (int r = 0; r < routeIndices.size(); ++r) {
        if (routeIndices[r] == keepIdx) {
            routeTable->selectRow(r);
            break;
        }
    }
}

void AdminWindow::createRoute()
{
    CreateRouteDialog dialog(this, &state);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    refreshAll();
    showMessage(QStringLiteral("已创建非每日计划空路线：%1（尚未添加列车）")
                    .arg(dialog.routeName));
}

void AdminWindow::deleteRoute()
{
    int row = routeTable != nullptr ? routeTable->currentRow() : -1;

    if (row < 0 || row >= routeIndices.size()) {
        showMessage(QStringLiteral("请先选择一条路线"), true);
        return;
    }
    const RouteDef *route = &state.routes.data[routeIndices[row]];
    std::string routeId = route->id;
    QString name = qs(route->name);

    if (route->is_daily != 0) {
        QMessageBox::information(
            this, QStringLiteral("不可删除"),
            QStringLiteral("路线 %1 是每日计划路线，不能删除；"
                           "仅可删除非每日计划的自定义路线。")
                .arg(name));
        return;
    }
    if (QMessageBox::question(
            this, QStringLiteral("删除路线"),
            QStringLiteral("确认删除自定义路线 %1（%2）？")
                .arg(name, qs(routeId.c_str()))) != QMessageBox::Yes) {
        return;
    }
    RailsysError error;

    if (service_route_delete(&state, routeId.c_str(), &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("删除失败"),
                             qs(error.message));
        return;
    }
    refreshAll();
    showMessage(QStringLiteral("已删除路线 %1").arg(name));
}

void AdminWindow::viewRoute()
{
    int row = routeTable != nullptr ? routeTable->currentRow() : -1;

    if (row < 0 || row >= routeIndices.size()) {
        showMessage(QStringLiteral("请先选择一条路线"), true);
        return;
    }
    const RouteDef *route = &state.routes.data[routeIndices[row]];
    Train temp;
    RailsysError error;
    const char *stops[MAX_ROUTE_STOPS];
    int k;

    memset(&temp, 0, sizeof(temp));
    snprintf(temp.id, sizeof(temp.id), "G0000");
    snprintf(temp.from, sizeof(temp.from), "%s", route->from);
    snprintf(temp.to, sizeof(temp.to), "%s", route->to);
    snprintf(temp.depart, sizeof(temp.depart), "%s", route->depart);
    snprintf(temp.current_station, sizeof(temp.current_station), "%s",
             route->from);
    if (route->stop_count > 0) {
        for (k = 0; k < route->stop_count; ++k) {
            stops[k] = route->stops[k];
        }
        railsys_error_clear(&error);
        if (route_plan_explicit(&state, &temp, stops,
                                route->stop_count, &error) != 0) {
            showMessage(qs(error.message), true);
            return;
        }
    } else if (route_plan_train(&state, &temp, &error) != 0) {
        showMessage(qs(error.message), true);
        return;
    }
    RouteDialog dialog(this, &state, &temp);
    dialog.exec();
}

void AdminWindow::dispatchRoute()
{
    int row = routeTable != nullptr ? routeTable->currentRow() : -1;

    if (row < 0 || row >= routeIndices.size()) {
        showMessage(QStringLiteral("请先选择一条路线"), true);
        return;
    }
    if (!date_can_edit(state.current_date, state.today)) {
        showMessage(QStringLiteral("当前日期只读，无法派车运行"), true);
        return;
    }
    const RouteDef *route = &state.routes.data[routeIndices[row]];
    if (route->stop_count < 2 && route->from[0] == '\0') {
        showMessage(QStringLiteral("路线数据不完整"), true);
        return;
    }
    QStringList candidates;
    std::vector<QString> ids;
    const QString newTrainOption =
        QStringLiteral("＋ 新建列车并运行…");

    for (int i = 0; i < state.templates.length; ++i) {
        const Train *t = &state.templates.data[i];
        char effective_station[32];

        if (daily_template_station(&state, t->id, state.current_date,
                                   effective_station) != 0) {
            snprintf(effective_station, sizeof(effective_station), "%s",
                     t->current_station);
        }
        if (strcmp(effective_station, route->from) != 0) {
            continue;
        }
        if (train_index_lookup(&state, t->id) != nullptr) {
            continue;
        }
        if (!trainHasFormation(&state, t->id)) {
            continue;
        }
        candidates << QStringLiteral("%1（当前站 %2，已编组）")
                          .arg(qs(t->id), qs(effective_station));
        ids.push_back(qs(t->id));
    }
    candidates << newTrainOption;
    bool ok = false;
    QString choice = QInputDialog::getItem(
        this, QStringLiteral("派车运行"),
        QStringLiteral("路线：%1（%2 → %3，%4）\n选择执行该路线的列车：")
            .arg(qs(route->name), qs(route->from), qs(route->to),
                 qs(route->depart)),
        candidates, 0, false, &ok);
    if (!ok || choice.isEmpty()) {
        return;
    }
    QString trainId;

    if (choice == newTrainOption) {
        QString defaultId;
        int prefixIndex = 0;

        // 找当前站可用的默认编号
        for (int n = 9501; n < 9999; ++n) {
            char cand[16];
            char first = route->id[0] == 'K' ? 'K' : 'G';

            snprintf(cand, sizeof(cand), "%c%d", first, n);
            if (seqlist_find_by_id(&state.templates, cand) == nullptr) {
                defaultId = qs(cand);
                break;
            }
            ++prefixIndex;
        }
        QString input = QInputDialog::getText(
            this, QStringLiteral("新建列车"),
            QStringLiteral("新车次编号（G/D/C/K 开头，当前站为 %1）:")
                .arg(qs(route->from)),
            QLineEdit::Normal, defaultId, &ok);
        if (!ok || input.trimmed().isEmpty()) {
            return;
        }
        trainId = input.trimmed().toUpper();
        RailsysError error;

        if (service_template_add(
                &state, trainId.toUtf8().constData(), route->from,
                &error) != 0) {
            QMessageBox::warning(this, QStringLiteral("创建列车失败"),
                                 qs(error.message));
            return;
        }
        if (QMessageBox::question(
                this, QStringLiteral("先编组后发车"),
                QStringLiteral("新车 %1 已创建，当前站 %2。\n"
                               "按运营规则需先完成编组才能发车，是否立即设置编组？")
                    .arg(trainId, qs(route->from))) != QMessageBox::Yes ||
            !setupFormationForTrain(trainId)) {
            refreshAll();
            return;
        }
        refreshAll();
    } else {
        int idx = candidates.indexOf(choice);
        if (idx < 0 || idx >= (int)ids.size()) {
            return;
        }
        trainId = ids[idx];
    }
    int dep = hmToMinutes(route->depart);
    QTime time;
    if (!pickTime(this, QStringLiteral("选择发车时间"),
                  dep >= 0 ? dep / 60 : 8, dep >= 0 ? dep % 60 : 0,
                  time)) {
        refreshAll();
        return;
    }
    RailsysError error;
    std::string routeId = route->id;

    if (service_create_train_on_route_def(
            &state, trainId.toUtf8().constData(), routeId.c_str(),
            timeString(time).toUtf8().constData(), &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("派车失败"),
                             qs(error.message));
        refreshAll();
        return;
    }
    refreshAll();
    const Train *created =
        train_index_lookup(&state, trainId.toUtf8().constData());

    if (created != nullptr) {
        showMessage(
            QStringLiteral("路线 %1 已添加列车 %2：%3 → %4，出发 %5，预计到达 %6")
                .arg(qs(route->name), qs(created->id), qs(created->from),
                     qs(created->to), qs(created->depart),
                     qs(created->arrive)));
    }
}

void AdminWindow::refreshDiagram()
{
    if (diagramLineCombo == nullptr || diagram == nullptr) {
        return;
    }
    QString keepId = diagramLineCombo->currentData().toString();
    bool needPopulate =
        diagramLineCombo->count() != state.rail_lines.length;

    if (needPopulate) {
        diagramLineCombo->blockSignals(true);
        diagramLineCombo->clear();
        for (int i = 0; i < state.rail_lines.length; ++i) {
            const RailLine *line = &state.rail_lines.data[i];

            diagramLineCombo->addItem(
                QStringLiteral("%1  %2（%3 站）")
                    .arg(qs(line->id), qs(line->name))
                    .arg(line->stop_count),
                qs(line->id));
        }
        int restore = keepId.isEmpty()
                          ? 0
                          : diagramLineCombo->findData(keepId);

        if (restore < 0) {
            restore = 0;
        }
        diagramLineCombo->setCurrentIndex(restore);
        diagramLineCombo->blockSignals(false);
    }
    if (diagramLineCombo->count() == 0) {
        diagram->setState(&state);
        diagram->setLineIndex(-1);
        if (diagramInfo != nullptr) {
            diagramInfo->setText(QStringLiteral("暂无线路数据"));
        }
        return;
    }
    int idx = diagramLineCombo->currentIndex();

    if (idx < 0) {
        idx = 0;
        diagramLineCombo->setCurrentIndex(0);
    }
    diagram->setSource(&state, idx);
    if (diagramInfo != nullptr) {
        const RailLine *line = &state.rail_lines.data[idx];

        diagramInfo->setText(
            QStringLiteral("%1 %2 · 经过本区段列车 %3 趟 · 当日共 %4 趟")
                .arg(qs(line->id), qs(line->name))
                .arg(diagram->visualizedTrainCount())
                .arg(state.trains.length));
    }
}

void AdminWindow::refreshStations()
{
    QString search = stationSearchEdit->text().trimmed();
    std::vector<int> rows;
    int counts[4] = {0, 0, 0, 0};

    for (int i = 0; i < state.stations.length; ++i) {
        const Station *s = &state.stations.data[i];
        int rank = stationRank(&state, s->station);
        if (rank >= 0 && rank < 4) {
            ++counts[rank];
        }
        if (!search.isEmpty() &&
            !qs(s->station).contains(search, Qt::CaseInsensitive) &&
            !qs(s->city).contains(search, Qt::CaseInsensitive) &&
            !qs(s->grade).contains(search, Qt::CaseInsensitive)) {
            continue;
        }
        rows.push_back(i);
    }
    std::stable_sort(rows.begin(), rows.end(), [this](int a, int b) {
        return stationRank(&state, state.stations.data[a].station) <
               stationRank(&state, state.stations.data[b].station);
    });
    stationIndices.clear();
    stationTable->setRowCount(rows.size());
    for (int r = 0; r < (int)rows.size(); ++r) {
        const Station *s = &state.stations.data[rows[r]];
        stationIndices.push_back(rows[r]);
        stationTable->setItem(r, 0, readOnlyItem(qs(s->station)));
        stationTable->setItem(r, 1, readOnlyItem(qs(s->city)));
        stationTable->setItem(r, 2, readOnlyItem(qs(s->grade)));
        stationTable->setItem(
            r, 3,
            readOnlyItem(rail_station_allowed_terminal(&state, s->station)
                             ? QStringLiteral("是")
                             : QStringLiteral("否")));
        if (stationRank(&state, s->station) == 0) {
            for (int c = 0; c < 4; ++c) {
                stationTable->item(r, c)->setBackground(
                    QColor("#fff3e0"));
            }
        }
    }
    stationTable->resizeColumnsToContents();
    Q_UNUSED(counts);
}

void AdminWindow::refreshGroups()
{
    QString search = groupSearchEdit->text().trimmed();
    int keep = currentGroupIndex;

    groupIndices.clear();
    for (int i = 0; i < state.group_count; ++i) {
        const Group *g = &state.groups[i];
        if (!search.isEmpty() &&
            !qs(g->train_id).contains(search, Qt::CaseInsensitive)) {
            continue;
        }
        groupIndices.push_back(i);
    }
    groupTable->setRowCount(groupIndices.size());
    int selectRow = -1;
    for (int r = 0; r < groupIndices.size(); ++r) {
        const Group *g = &state.groups[groupIndices[r]];
        int count = 0;
        for (const Coach *c = g->head; c != nullptr; c = c->next) {
            ++count;
        }
        groupTable->setItem(r, 0, readOnlyItem(qs(g->train_id)));
        groupTable->setItem(r, 1, readOnlyItem(QString::number(count)));
        if (groupIndices[r] == keep) {
            selectRow = r;
        }
    }
    groupTable->resizeColumnsToContents();
    if (selectRow >= 0) {
        groupTable->selectRow(selectRow);
    } else if (!groupIndices.isEmpty()) {
        groupTable->selectRow(0);
        currentGroupIndex = groupIndices[0];
    } else {
        currentGroupIndex = -1;
    }
    refreshCoaches();
    refreshPassengers();
}

void AdminWindow::refreshCoaches()
{
    const Group *group = selectedGroup();
    int row = 0;

    if (group == nullptr) {
        coachTable->setRowCount(0);
        return;
    }
    std::vector<const Coach *> coaches;
    for (const Coach *c = group->head; c != nullptr; c = c->next) {
        coaches.push_back(c);
    }
    coachTable->setRowCount(coaches.size());
    for (const Coach *c : coaches) {
        const CoachType *type =
            coach_type_find(&state.coach_types, c->type_id);
        int used = 0;
        for (int i = 0; i < c->seats.capacity; ++i) {
            if (c->seats.slots[i].used != 0) {
                ++used;
            }
        }
        coachTable->setItem(row, 0, readOnlyItem(qs(c->id)));
        coachTable->setItem(
            row, 1,
            readOnlyItem(qs(type != nullptr ? type->name : c->type_id)));
        coachTable->setItem(row, 2,
                            readOnlyItem(QString::number(c->seats.capacity)));
        coachTable->setItem(row, 3,
                            readOnlyItem(QString::number(used)));
        ++row;
    }
    coachTable->resizeColumnsToContents();
}

void AdminWindow::refreshPassengers()
{
    int keep = passengerGroupCombo->currentData().toInt();
    QString search = passengerSearchEdit != nullptr
                         ? passengerSearchEdit->text().trimmed()
                         : QString();

    passengerGroupCombo->blockSignals(true);
    passengerGroupCombo->clear();
    for (int i = 0; i < state.group_count; ++i) {
        const char *trainId = state.groups[i].train_id;
        const Train *train =
            train_index_lookup(&state, trainId);

        if (train == nullptr) {
            continue;
        }
        if (!search.isEmpty() &&
            !qs(train->id).contains(search, Qt::CaseInsensitive) &&
            !qs(train->from).contains(search, Qt::CaseInsensitive) &&
            !qs(train->to).contains(search, Qt::CaseInsensitive)) {
            continue;
        }
        passengerGroupCombo->addItem(
            QStringLiteral("%1  %2 → %3")
                .arg(qs(trainId), qs(train->from), qs(train->to)),
            i);
    }
    int comboIndex = passengerGroupCombo->findData(keep);
    if (comboIndex < 0 && passengerGroupCombo->count() > 0) {
        comboIndex = 0;
    }
    passengerGroupCombo->setCurrentIndex(comboIndex);
    passengerGroupCombo->blockSignals(false);

    int groupIdx = passengerGroupCombo->currentData().toInt();
    if (groupIdx < 0 || groupIdx >= state.group_count) {
        passengerTable->setRowCount(0);
        return;
    }
    const char *trainId = state.groups[groupIdx].train_id;
    std::vector<int> rows;
    for (int i = 0; i < state.passengers.length; ++i) {
        if (strcmp(state.passengers.data[i].train_id, trainId) == 0) {
            rows.push_back(i);
        }
    }
    passengerTable->setRowCount(rows.size());
    for (int r = 0; r < (int)rows.size(); ++r) {
        const Passenger *p = &state.passengers.data[rows[r]];
        passengerTable->setItem(r, 0, readOnlyItem(qs(p->name)));
        passengerTable->setItem(r, 1, readOnlyItem(qs(p->id_number)));
        passengerTable->setItem(r, 2, readOnlyItem(qs(p->phone)));
        passengerTable->setItem(r, 3, readOnlyItem(qs(p->email)));
        passengerTable->setItem(r, 4, readOnlyItem(qs(p->coach_id)));
        passengerTable->setItem(r, 5, readOnlyItem(qs(p->seat_id)));
        passengerTable->setItem(r, 6, readOnlyItem(qs(p->board)));
        passengerTable->setItem(r, 7, readOnlyItem(qs(p->alight)));
    }
    passengerTable->resizeColumnsToContents();
}

void AdminWindow::showTrainRoute()
{
    const Train *train = selectedTrain();
    if (train == nullptr) {
        showMessage(QStringLiteral("请先选择车次"), true);
        return;
    }
    RouteDialog dialog(this, &state, train);
    dialog.exec();
}

void AdminWindow::editTrip()
{
    const Train *train = selectedTrain();

    if (train == nullptr) {
        showMessage(QStringLiteral("请先选择车次"), true);
        return;
    }
    if (!date_can_edit(state.current_date, state.today)) {
        showMessage(QStringLiteral("当前日期只读，无法修改行程"), true);
        return;
    }
    Train snapshot = *train;
    TrainTripDialog dialog(this, &state, &snapshot);

    if (dialog.exec() == QDialog::Accepted && dialog.changed) {
        refreshAll();
        const Train *updated = seqlist_find_by_id(
            &state.trains, dialog.resultTrainId.toUtf8().constData());

        if (updated != nullptr) {
            showMessage(
                QStringLiteral("已修改行程：执行列车 %1，%2 → %3，出发 %4，预计到达 %5")
                    .arg(qs(updated->id), qs(updated->from),
                         qs(updated->to), qs(updated->depart),
                         qs(updated->arrive)));
        }
    }
}

void AdminWindow::deleteTrain()
{
    const Train *train = selectedTrain();
    if (train == nullptr) {
        showMessage(QStringLiteral("请先选择车次"), true);
        return;
    }
    if (QMessageBox::question(
            this, QStringLiteral("删除车次"),
            QStringLiteral("确认删除车次 %1？").arg(qs(train->id))) !=
        QMessageBox::Yes) {
        return;
    }
    RailsysError error;
    std::string id = train->id;
    if (service_train_del(&state, id.c_str(), &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("删除失败"),
                             qs(error.message));
        return;
    }
    refreshAll();
    showMessage(QStringLiteral("已删除车次 %1").arg(qs(id.c_str())));
}

bool AdminWindow::setupFormationForTrain(const QString &trainId)
{
    bool ok = false;
    QStringList modes = {QStringLiteral("模板编组"),
                         QStringLiteral("自定义编组")};
    QString mode = QInputDialog::getItem(
        this, QStringLiteral("设置编组"),
        QStringLiteral("为列车 %1 选择编组方式:").arg(trainId),
        modes, 0, false, &ok);
    if (!ok) {
        return false;
    }
    RailsysError error;
    if (mode == modes[0]) {
        QStringList tplNames;
        for (int i = 0; i < state.formation_templates.length; ++i) {
            tplNames << qs(state.formation_templates.data[i].name);
        }
        QString name = QInputDialog::getItem(
            this, QStringLiteral("选择模板编组"),
            QStringLiteral("模板:"), tplNames, 0, false, &ok);
        if (!ok) {
            return false;
        }
        int idx = tplNames.indexOf(name);
        const FormationTemplate *tpl =
            &state.formation_templates.data[idx];
        if (service_group_create(
                &state, trainId.toUtf8().constData(),
                tpl->type_ids[0], &error) != 0) {
            QMessageBox::warning(this, QStringLiteral("创建编组失败"),
                                 qs(error.message));
            return false;
        }
        for (int c = 1; c < tpl->coach_count; ++c) {
            if (service_group_add_coach(
                    &state, trainId.toUtf8().constData(), nullptr,
                    tpl->type_ids[c], &error) != 0) {
                QMessageBox::warning(this, QStringLiteral("创建编组失败"),
                                     qs(error.message));
                return true;
            }
        }
        return true;
    }
    QStringList typeNames;
    std::vector<QString> typeIds;
    for (int i = 0; i < state.coach_types.length; ++i) {
        typeNames << qs(state.coach_types.data[i].name);
        typeIds.push_back(qs(state.coach_types.data[i].id));
    }
    QString name = QInputDialog::getItem(
        this, QStringLiteral("自定义编组"),
        QStringLiteral("第一节车厢类型:"), typeNames, 0, false, &ok);
    if (!ok) {
        return false;
    }
    int idx = typeNames.indexOf(name);
    if (service_group_create(
            &state, trainId.toUtf8().constData(),
            typeIds[idx].toUtf8().constData(), &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("创建编组失败"),
                             qs(error.message));
        return false;
    }
    return true;
}

void AdminWindow::configureFormation()
{
    const Train *tpl = selectedTemplate();

    if (tpl == nullptr) {
        showMessage(QStringLiteral("请先选择一辆列车"), true);
        return;
    }
    if (!date_can_edit(state.current_date, state.today)) {
        showMessage(QStringLiteral("当前日期只读，无法编辑编组"), true);
        return;
    }
    std::string trainId = tpl->id;
    if (trainHasFormation(&state, trainId.c_str())) {
        Group *g = group_find(state.groups, state.group_count,
                              trainId.c_str());
        int count = 0;

        for (const Coach *c = g != nullptr ? g->head : nullptr;
             c != nullptr; c = c->next) {
            ++count;
        }
        showMessage(QStringLiteral("列车 %1 已编组（%2 节车厢），可在编组页继续调整")
                        .arg(qs(trainId.c_str()))
                        .arg(count));
        if (groupSearchEdit != nullptr) {
            groupSearchEdit->setText(qs(trainId.c_str()));
        }
        tabs->setCurrentIndex(5);
        return;
    }
    if (!setupFormationForTrain(qs(trainId.c_str()))) {
        return;
    }
    refreshAll();
    showMessage(
        QStringLiteral("已为列车 %1 完成编组，现在可以点击“选择路线发车”")
            .arg(qs(trainId.c_str())));
}

void AdminWindow::createGroup()
{
    if (!date_can_edit(state.current_date, state.today)) {
        showMessage(QStringLiteral("当前日期只读，无法新建编组"), true);
        return;
    }
    QStringList candidates;
    std::vector<QString> ids;

    for (int i = 0; i < state.templates.length; ++i) {
        const Train *tpl = &state.templates.data[i];

        if (trainHasFormation(&state, tpl->id)) {
            continue;
        }
        bool isToday =
            train_index_lookup(&state, tpl->id) != nullptr;
        char effective_station[32];

        if (daily_template_station(&state, tpl->id, state.current_date,
                                   effective_station) != 0) {
            snprintf(effective_station, sizeof(effective_station), "%s",
                     tpl->current_station);
        }
        candidates << QStringLiteral("%1（%2，当前站 %3，未编组）")
                          .arg(qs(tpl->id),
                               isToday ? QStringLiteral("今日车次")
                                       : QStringLiteral("列车模板"),
                               qs(effective_station));
        ids.push_back(qs(tpl->id));
    }
    for (int i = 0; i < state.trains.length; ++i) {
        const char *id = state.trains.data[i].id;

        if (trainHasFormation(&state, id)) {
            continue;
        }
        if (seqlist_find_by_id((SeqList *)&state.templates, id) !=
            nullptr) {
            continue;
        }
        candidates << QStringLiteral("%1（今日车次，当前站 %2，未编组）")
                          .arg(qs(id), qs(state.trains.data[i].from));
        ids.push_back(qs(id));
    }
    if (candidates.isEmpty()) {
        showMessage(QStringLiteral("所有列车均已完成编组"), false);
        return;
    }
    bool ok = false;
    QString choice = QInputDialog::getItem(
        this, QStringLiteral("新建编组"),
        QStringLiteral("选择未编组的列车（含尚未发车的备用列车）:"),
        candidates, 0, false, &ok);
    if (!ok || choice.isEmpty()) {
        return;
    }
    int idx = candidates.indexOf(choice);

    if (idx < 0 || idx >= (int)ids.size()) {
        return;
    }
    QString trainId = ids[idx];

    if (!setupFormationForTrain(trainId)) {
        return;
    }
    refreshAll();
    showMessage(QStringLiteral("已为 %1 创建编组").arg(trainId));
}

void AdminWindow::addCoach()
{
    const Group *group = selectedGroup();
    if (group == nullptr) {
        showMessage(QStringLiteral("请先选择编组"), true);
        return;
    }
    if (!date_can_edit(state.current_date, state.today)) {
        showMessage(QStringLiteral("当前日期只读"), true);
        return;
    }
    QStringList typeNames;
    std::vector<QString> typeIds;
    for (int i = 0; i < state.coach_types.length; ++i) {
        typeNames << qs(state.coach_types.data[i].name);
        typeIds.push_back(qs(state.coach_types.data[i].id));
    }
    bool ok = false;
    QString name = QInputDialog::getItem(
        this, QStringLiteral("入栈车厢"), QStringLiteral("选择车厢类型:"),
        typeNames, 0, false, &ok);
    if (!ok) {
        return;
    }
    std::string trainId = group->train_id;
    RailsysError error;
    int idx = typeNames.indexOf(name);
    if (service_group_add_coach(&state, trainId.c_str(), nullptr,
                                typeIds[idx].toUtf8().constData(),
                                &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("入栈失败"),
                             qs(error.message));
        return;
    }
    refreshGroups();
    showMessage(QStringLiteral("已向 %1 入栈一节%2")
                    .arg(qs(trainId.c_str()), name));
}

void AdminWindow::popCoach()
{
    const Group *group = selectedGroup();
    if (group == nullptr) {
        showMessage(QStringLiteral("请先选择编组"), true);
        return;
    }
    if (!date_can_edit(state.current_date, state.today)) {
        showMessage(QStringLiteral("当前日期只读"), true);
        return;
    }
    std::string trainId = group->train_id;
    char popped[16];
    RailsysError error;
    if (service_group_pop_coach(&state, trainId.c_str(), popped,
                                sizeof(popped), &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("出栈失败"),
                             qs(error.message));
        return;
    }
    refreshGroups();
    showMessage(QStringLiteral("已从 %1 弹出 %2")
                    .arg(qs(trainId.c_str()), qs(popped)));
}

void AdminWindow::changeCoachType()
{
    const Group *group = selectedGroup();
    const Coach *coach = selectedCoach();
    if (group == nullptr || coach == nullptr) {
        showMessage(QStringLiteral("请先选择一节车厢"), true);
        return;
    }
    QStringList typeNames;
    std::vector<QString> typeIds;
    for (int i = 0; i < state.coach_types.length; ++i) {
        typeNames << qs(state.coach_types.data[i].name);
        typeIds.push_back(qs(state.coach_types.data[i].id));
    }
    bool ok = false;
    QString name = QInputDialog::getItem(
        this, QStringLiteral("修改车厢类型"),
        QStringLiteral("选择新的类型:"), typeNames, 0, false, &ok);
    if (!ok) {
        return;
    }
    std::string trainId = group->train_id;
    std::string coachId = coach->id;
    int idx = typeNames.indexOf(name);
    RailsysError error;
    if (service_group_update_coach_type(
            &state, trainId.c_str(), coachId.c_str(),
            typeIds[idx].toUtf8().constData(), &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("修改失败"),
                             qs(error.message));
        return;
    }
    refreshGroups();
    showMessage(QStringLiteral("已将 %1 / %2 改为 %3")
                    .arg(qs(trainId.c_str()), qs(coachId.c_str()), name));
}

void AdminWindow::clearCoachSeats()
{
    const Group *group = selectedGroup();
    const Coach *coach = selectedCoach();
    if (group == nullptr || coach == nullptr) {
        showMessage(QStringLiteral("请先选择一节车厢"), true);
        return;
    }
    if (QMessageBox::question(
            this, QStringLiteral("清空座席"),
            QStringLiteral("确认取消 %1 / %2 的全部座席占用？")
                .arg(qs(group->train_id), qs(coach->id))) !=
        QMessageBox::Yes) {
        return;
    }
    std::string trainId = group->train_id;
    std::string coachId = coach->id;
    RailsysError error;
    int cleared = 0;
    if (service_seat_clear_coach(&state, trainId.c_str(),
                                 coachId.c_str(), &cleared,
                                 &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("清空失败"),
                             qs(error.message));
        return;
    }
    refreshCoaches();
    showMessage(QStringLiteral("已取消 %1 / %2 的 %3 个座席")
                    .arg(qs(trainId.c_str()), qs(coachId.c_str()))
                    .arg(cleared));
}

void AdminWindow::showSeatMap()
{
    const Group *group = selectedGroup();
    const Coach *coach = selectedCoach();
    if (group == nullptr || coach == nullptr) {
        showMessage(QStringLiteral("请先选择一节车厢"), true);
        return;
    }
    std::string trainId = group->train_id;
    std::string coachId = coach->id;
    SeatDialog dialog(this, &state, qs(trainId.c_str()),
                      qs(coachId.c_str()));
    dialog.exec();
    refreshCoaches();
}

void AdminWindow::showMessage(const QString &text, bool error)
{
    if (error) {
        statusBar()->setStyleSheet("color:#c62828;font-weight:600;");
    } else {
        statusBar()->setStyleSheet("color:#2e7d32;font-weight:600;");
    }
    statusBar()->showMessage(text, 6000);
}
