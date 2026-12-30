#include "ticketwindow.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QDateEdit>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QTimer>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstring>
#include <vector>


static QString timeWithDayText(const char *text, int abs_min)
{
    QString value = qs(text);

    if (abs_min >= 24 * 60) {
        value = QStringLiteral("次日 ") + value;
    }
    return value;
}

TicketWindow::TicketWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("railsys 购票系统"));
    resize(1040, 740);
    setMinimumSize(900, 640);
    memset(&state, 0, sizeof(state));
    railsys_state_init(&state);

    QWidget *central = new QWidget(this);
    QVBoxLayout *root = new QVBoxLayout(central);
    root->setContentsMargins(18, 14, 18, 14);
    root->setSpacing(10);

    // 顶部标题栏
    QWidget *hero = new QWidget(central);
    hero->setObjectName(QStringLiteral("hero"));
    QHBoxLayout *heroLayout = new QHBoxLayout(hero);
    heroLayout->setContentsMargins(20, 12, 16, 12);
    heroLayout->setSpacing(10);
    QVBoxLayout *titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    QLabel *title = new QLabel(QStringLiteral("乘客购票"), hero);
    title->setObjectName(QStringLiteral("heroTitle"));
    QLabel *sub = new QLabel(
        QStringLiteral("全国铁路客运 · 选择行程与座位并出票"), hero);
    sub->setObjectName(QStringLiteral("heroSub"));
    titleCol->addWidget(title);
    titleCol->addWidget(sub);
    heroLayout->addLayout(titleCol);
    heroLayout->addSpacing(16);
    QLabel *dateLabel = new QLabel(QStringLiteral("出行日期:"), hero);
    dateLabel->setObjectName(QStringLiteral("heroSub"));
    QPushButton *prevDateBtn = new QPushButton(QStringLiteral("‹"), hero);
    prevDateBtn->setToolTip(QStringLiteral("前一天"));
    prevDateBtn->setFixedWidth(34);
    dateEdit = new QDateEdit(hero);
    dateEdit->setCalendarPopup(true);
    dateEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    dateEdit->setToolTip(
        QStringLiteral("选择出行日期：可购买今天起 15 天内的车票；切换日期会重新加载当天车次与余票"));
    QPushButton *nextDateBtn = new QPushButton(QStringLiteral("›"), hero);
    nextDateBtn->setToolTip(QStringLiteral("后一天"));
    nextDateBtn->setFixedWidth(34);
    QPushButton *todayDateBtn = new QPushButton(
        QStringLiteral("今天"), hero);
    heroLayout->addWidget(dateLabel);
    heroLayout->addWidget(prevDateBtn);
    heroLayout->addWidget(dateEdit);
    heroLayout->addWidget(nextDateBtn);
    heroLayout->addWidget(todayDateBtn);
    {
        char todayBuf[DATE_TEXT];
        QDate todayDate;

        date_today(todayBuf);
        todayDate = QDate::fromString(qs(todayBuf),
                                      QStringLiteral("yyyy-MM-dd"));
        updatingDate = true;
        dateEdit->setDateRange(todayDate, todayDate.addDays(15));
        dateEdit->setDate(todayDate);
        updatingDate = false;
    }
    heroLayout->addStretch();
    stepLabel = new QLabel(hero);
    stepLabel->setObjectName(QStringLiteral("heroChip"));
    heroLayout->addWidget(stepLabel);
    QPushButton *backMenu = new QPushButton(
        QStringLiteral("返回主菜单"), hero);
    backMenu->setCursor(Qt::PointingHandCursor);
    heroLayout->addWidget(backMenu);
    root->addWidget(hero);
    connect(backMenu, &QPushButton::clicked, this,
            [this]() { this->close(); });
    connect(prevDateBtn, &QPushButton::clicked, this,
            [this]() { changeTicketDate(-1); });
    connect(nextDateBtn, &QPushButton::clicked, this,
            [this]() { changeTicketDate(1); });
    connect(todayDateBtn, &QPushButton::clicked, this, [this]() {
        char todayBuf[DATE_TEXT];
        QDate todayDate;

        date_today(todayBuf);
        todayDate = QDate::fromString(qs(todayBuf),
                                      QStringLiteral("yyyy-MM-dd"));
        if (dateEdit != nullptr && dateEdit->date() != todayDate) {
            dateEdit->setDate(todayDate);
        } else if (loaded) {
            reloadDate(qs(todayBuf));
        }
    });
    connect(dateEdit, &QDateEdit::dateChanged, this,
            [this](const QDate &date) {
                if (updatingDate || !loaded) {
                    return;
                }
                QString text = date.toString(QStringLiteral("yyyy-MM-dd"));
                if (text != dateText) {
                    reloadDate(text);
                }
            });

    // 步骤条
    QHBoxLayout *stepper = new QHBoxLayout();
    stepper->setContentsMargins(6, 2, 6, 2);
    stepper->setSpacing(8);
    const char *stepNames[5] = {"1 选择行程", "2 选择车次", "3 选择席别",
                                "4 车厢与座位", "5 乘客信息"};
    for (int i = 0; i < 5; ++i) {
        stepPills[i] = new QLabel(qs(stepNames[i]), central);
        stepPills[i]->setObjectName(QStringLiteral("stepPill"));
        stepPills[i]->setProperty("stepState", QStringLiteral("todo"));
        stepPills[i]->setAlignment(Qt::AlignCenter);
        stepper->addWidget(stepPills[i]);
        if (i < 4) {
            QLabel *sep = new QLabel(QStringLiteral("›"), central);
            sep->setObjectName(QStringLiteral("stepSep"));
            stepper->addWidget(sep);
        }
    }
    stepper->addStretch();
    root->addLayout(stepper);

    stack = new QStackedWidget(this);
    root->addWidget(stack, 1);

    buildPage1();
    buildPage2();
    buildPage3();
    buildSeatPage();
    buildPage4();
    buildPage5();
    buildTransferPage();

    setCentralWidget(central);

    reload();
}

TicketWindow::~TicketWindow()
{
    railsys_state_destroy(&state);
}

void TicketWindow::reload()
{
    char today[DATE_TEXT];
    QString target;

    if (dateEdit != nullptr) {
        target = dateEdit->date().toString(QStringLiteral("yyyy-MM-dd"));
    }
    if (target.isEmpty()) {
        date_today(today);
        target = qs(today);
    }
    reloadDate(target);
}

void TicketWindow::reloadDate(const QString &date)
{
    RailsysError error;
    QString oldDate = dateText;

    if (loaded) {
        railsys_state_destroy(&state);
        railsys_state_init(&state);
        loaded = false;
    }
    if (railsys_state_load_date(&state, date.toUtf8().constData(),
                                &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("日期加载失败"),
                             qs(error.message));
        if (dateEdit != nullptr && !oldDate.isEmpty()) {
            updatingDate = true;
            dateEdit->setDate(QDate::fromString(
                oldDate, QStringLiteral("yyyy-MM-dd")));
            updatingDate = false;
        }
        return;
    }
    loaded = true;
    dateText = date;
    if (dateEdit != nullptr) {
        updatingDate = true;
        dateEdit->setDate(QDate::fromString(
            date, QStringLiteral("yyyy-MM-dd")));
        updatingDate = false;
    }
    if (stepLabel != nullptr) {
        stepLabel->setText(QStringLiteral("日期 ") + dateText +
                           QStringLiteral(" · ") + planDayName(dateText));
    }
    resetFlow();
}

void TicketWindow::changeTicketDate(int days)
{
    if (dateEdit == nullptr) {
        return;
    }
    QDate target = dateEdit->date().addDays(days);

    if (target < dateEdit->minimumDate()) {
        target = dateEdit->minimumDate();
    }
    if (target > dateEdit->maximumDate()) {
        target = dateEdit->maximumDate();
    }
    if (target != dateEdit->date()) {
        dateEdit->setDate(target);
    }
}

void TicketWindow::resetFlow()
{
    fromStation.clear();
    toStation.clear();
    selectedTrainIndex = -1;
    selectedTypeId.clear();
    selectedTypeName.clear();
    selectedCoachId.clear();
    selectedSeatId.clear();
    transferMode = false;
    hasActivePlan = false;
    transferLeg = 0;
    transferPlans.clear();
    leg1Coach.clear();
    leg1Seat.clear();
    leg2Coach.clear();
    leg2Seat.clear();
    if (directModeBtn != nullptr) {
        directModeBtn->blockSignals(true);
        directModeBtn->setChecked(false);
        directModeBtn->setEnabled(false);
        directModeBtn->blockSignals(false);
    }
    if (transferModeBtn != nullptr) {
        transferModeBtn->blockSignals(true);
        transferModeBtn->setChecked(false);
        transferModeBtn->setEnabled(false);
        transferModeBtn->blockSignals(false);
    }
    if (next1Button != nullptr) {
        next1Button->setText(QStringLiteral("请先选择行程与出行方式"));
        next1Button->setEnabled(false);
    }
    if (modeHint != nullptr) {
        modeHint->setText(
            QStringLiteral("请先选择出发地与目的地，再选择“直达”或“中转”。"));
    }
    fromSearch->clear();
    toSearch->clear();
    fromList->clearSelection();
    toList->clearSelection();
    fillStationList(fromList, QString());
    fillStationList(toList, QString());
    if (nameEdit != nullptr) {
        nameEdit->clear();
        idEdit->clear();
        phoneEdit->clear();
        emailEdit->clear();
        formError->clear();
    }
    updateNext1();
    gotoPage(0);
}

void TicketWindow::setStepText(const QString &text)
{
    Q_UNUSED(text);
    stepLabel->setText(QStringLiteral("日期 ") + dateText + QStringLiteral(" · ") +
                       planDayName(dateText));
}

void TicketWindow::updateStepper(int currentPage)
{
    for (int i = 0; i < 5; ++i) {
        if (stepPills[i] == nullptr) {
            continue;
        }
        QString state = QStringLiteral("todo");

        if (currentPage >= 5 || i < currentPage) {
            state = QStringLiteral("done");
        } else if (i == currentPage) {
            state = QStringLiteral("active");
        }
        stepPills[i]->setProperty("stepState", state);
        stepPills[i]->style()->unpolish(stepPills[i]);
        stepPills[i]->style()->polish(stepPills[i]);
        stepPills[i]->update();
    }
}

void TicketWindow::addScrollablePage(QWidget *page, int minHeight)
{
    page->setMinimumHeight(minHeight);
    QScrollArea *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    stack->addWidget(scroll);
}

void TicketWindow::gotoPage(int index)
{
    stack->setCurrentIndex(index);
    {
        int step = index;

        if (index == 6) {
            step = 1;
        }
        updateStepper(step);
    }
    switch (index) {
    case 0:
        setStepText(QStringLiteral("第 1 步 / 共 5 步 · 选择出发地与目的地"));
        break;
    case 1:
        setStepText(QStringLiteral("第 2 步 / 共 5 步 · 选择车次"));
        break;
    case 2:
        setStepText(QStringLiteral("第 3 步 / 共 5 步 · 选择座位类型"));
        break;
    case 3:
        setStepText(QStringLiteral("第 4 步 / 共 5 步 · 选择车厢与座位"));
        break;
    case 4:
        setStepText(QStringLiteral("第 5 步 / 共 5 步 · 填写乘客信息"));
        {
            QLabel *formHead = findChild<QLabel *>("formSummary");
            const Train *train = selectedTrain();
            if (formHead != nullptr) {
                if (transferMode && hasActivePlan) {
                    formHead->setText(
                        QStringLiteral("中转：%1 %2→%3（%4） + %5 %3→%6（%7）   %8   第一程 %9/%10   第二程 %11/%12")
                            .arg(qs(activePlan.train1), fromStation,
                                 qs(activePlan.transfer),
                                 timeWithDayText(activePlan.arr1,
                                                 activePlan.arr1_abs),
                                 qs(activePlan.train2), toStation,
                                 timeWithDayText(activePlan.arr2,
                                                 activePlan.arr2_abs),
                                 selectedTypeName, leg1Coach, leg1Seat,
                                 leg2Coach, leg2Seat));
                } else if (train != nullptr) {
                    QString segDep;
                    QString segArr;
                    int segDuration = 0;

                    segmentTimes(
                        train, fromStation.toUtf8().constData(),
                        toStation.toUtf8().constData(), &segDep, &segArr,
                        &segDuration);
                    formHead->setText(
                        QStringLiteral("%1   %2 → %3   预计 %4 到达   "
                                       "%5   %6 / %7")
                            .arg(qs(train->id), fromStation, toStation,
                                 segArr, selectedTypeName,
                                 selectedCoachId, selectedSeatId));
                }
            }
        }
        break;
    case 5:
        setStepText(QStringLiteral("购票完成"));
        break;
    case 6:
        setStepText(QStringLiteral("第 2 步 / 共 5 步 · 选择中转方案"));
        break;
    default:
        break;
    }
}

void TicketWindow::fillStationList(QListWidget *list, const QString &filter)
{
    QListWidget *other = list == fromList ? toList : fromList;
    QString otherStation = list == fromList ? toStation : fromStation;
    QStringList names;
    QStringList labels;

    list->clear();
    for (int i = 0; i < state.stations.length; ++i) {
        const Station *s = &state.stations.data[i];
        QString name = qs(s->station);
        QString city = qs(s->city);
        if (!filter.isEmpty() &&
            !name.contains(filter, Qt::CaseInsensitive) &&
            !city.contains(filter, Qt::CaseInsensitive)) {
            continue;
        }
        names << name;
        labels << name;
    }
    // 按等级排序
    std::vector<int> order;
    for (int i = 0; i < state.stations.length; ++i) {
        const Station *s = &state.stations.data[i];
        QString name = qs(s->station);
        if (!filter.isEmpty() &&
            !name.contains(filter, Qt::CaseInsensitive) &&
            !qs(s->city).contains(filter, Qt::CaseInsensitive)) {
            continue;
        }
        order.push_back(i);
    }
    std::stable_sort(order.begin(), order.end(), [this](int a, int b) {
        return stationRank(&state, state.stations.data[a].station) <
               stationRank(&state, state.stations.data[b].station);
    });
    for (int idx : order) {
        const Station *s = &state.stations.data[idx];
        QListWidgetItem *item = new QListWidgetItem(
            QStringLiteral("%1  %2").arg(qs(s->station), qs(s->city)));
        item->setData(Qt::UserRole, qs(s->station));
        list->addItem(item);
    }
    // 恢复选中
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->data(Qt::UserRole).toString() == otherStation) {
            // 如果是对侧列表不应选中，忽略
        }
    }
    Q_UNUSED(other);
    Q_UNUSED(otherStation);
    Q_UNUSED(names);
    Q_UNUSED(labels);
}

void TicketWindow::buildPage1()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setSpacing(10);

    QLabel *tip = new QLabel(
        QStringLiteral("请选择上车站（出发地）与下车站（目的地），可在经停站上下车。"),
        page);
    tip->setObjectName(QStringLiteral("muted"));
    layout->addWidget(tip);

    QHBoxLayout *lists = new QHBoxLayout();
    QGroupBox *fromBox = new QGroupBox(QStringLiteral("出发地"), page);
    QVBoxLayout *fromLayout = new QVBoxLayout(fromBox);
    fromSearch = new QLineEdit(fromBox);
    fromSearch->setPlaceholderText(QStringLiteral("搜索站点或城市"));
    fromList = new QListWidget(fromBox);
    fromLayout->addWidget(fromSearch);
    fromLayout->addWidget(fromList, 1);

    QGroupBox *toBox = new QGroupBox(QStringLiteral("目的地"), page);
    QVBoxLayout *toLayout = new QVBoxLayout(toBox);
    toSearch = new QLineEdit(toBox);
    toSearch->setPlaceholderText(QStringLiteral("搜索站点或城市"));
    toList = new QListWidget(toBox);
    toLayout->addWidget(toSearch);
    toLayout->addWidget(toList, 1);

    QPushButton *swapBtn = new QPushButton(QStringLiteral("互换"), page);
    swapBtn->setToolTip(QStringLiteral("交换出发地与目的地"));
    swapBtn->setFixedWidth(58);
    swapBtn->setMinimumHeight(38);
    swapBtn->setCursor(Qt::PointingHandCursor);
    lists->addWidget(fromBox, 1);
    lists->addWidget(swapBtn, 0, Qt::AlignVCenter);
    lists->addWidget(toBox, 1);
    layout->addLayout(lists, 1);

    pickedLabel = new QLabel(
        QStringLiteral("请选择出发地与目的地"), page);
    pickedLabel->setObjectName(QStringLiteral("routeBox"));
    layout->addWidget(pickedLabel);

    QHBoxLayout *modeTitleRow = new QHBoxLayout();
    QLabel *modeTitle = new QLabel(
        QStringLiteral("选择出行方式"), page);
    modeTitle->setObjectName(QStringLiteral("cardTitle"));
    QLabel *modeTip = new QLabel(
        QStringLiteral("（选好路线后点击下方按钮切换）"), page);
    modeTip->setObjectName(QStringLiteral("muted"));
    modeTitleRow->addWidget(modeTitle);
    modeTitleRow->addWidget(modeTip);
    modeTitleRow->addStretch();
    layout->addLayout(modeTitleRow);

    QHBoxLayout *modeRow = new QHBoxLayout();
    modeRow->setSpacing(14);
    directModeBtn = new QPushButton(
        QStringLiteral("直达"), page);
    directModeBtn->setObjectName(QStringLiteral("modeDirect"));
    directModeBtn->setCheckable(true);
    directModeBtn->setEnabled(false);
    directModeBtn->setCursor(Qt::PointingHandCursor);
    directModeBtn->setToolTip(
        QStringLiteral("同一趟列车直达目的地，无需换乘"));
    transferModeBtn = new QPushButton(
        QStringLiteral("中转"), page);
    transferModeBtn->setObjectName(QStringLiteral("modeTransfer"));
    transferModeBtn->setCheckable(true);
    transferModeBtn->setEnabled(false);
    transferModeBtn->setCursor(Qt::PointingHandCursor);
    transferModeBtn->setToolTip(
        QStringLiteral("两程列车换乘，按到达/历时/等待/出发多关键字优选"));
    QButtonGroup *modeGroup = new QButtonGroup(page);
    modeGroup->setExclusive(true);
    modeGroup->addButton(directModeBtn);
    modeGroup->addButton(transferModeBtn);
    modeRow->addWidget(directModeBtn, 1);
    modeRow->addWidget(transferModeBtn, 1);
    layout->addLayout(modeRow);

    modeHint = new QLabel(
        QStringLiteral("请先选择出发地与目的地，再选择“直达”或“中转”。"),
        page);
    modeHint->setObjectName(QStringLiteral("modeHint"));
    modeHint->setWordWrap(true);
    layout->addWidget(modeHint);

    QHBoxLayout *buttons = new QHBoxLayout();
    next1Button = new QPushButton(
        QStringLiteral("请先选择行程与出行方式"), page);
    next1Button->setObjectName("primary");
    next1Button->setEnabled(false);
    next1Button->setMinimumHeight(40);
    buttons->addStretch();
    buttons->addWidget(next1Button);
    layout->addLayout(buttons);
    addScrollablePage(page, 560);

    connect(fromSearch, &QLineEdit::textChanged, this,
            [this](const QString &text) {
                QString keep = fromStation;
                fillStationList(fromList, text);
                for (int i = 0; i < fromList->count(); ++i) {
                    if (fromList->item(i)->data(Qt::UserRole).toString() ==
                        keep) {
                        fromList->setCurrentRow(i);
                        break;
                    }
                }
            });
    connect(toSearch, &QLineEdit::textChanged, this,
            [this](const QString &text) {
                QString keep = toStation;
                fillStationList(toList, text);
                for (int i = 0; i < toList->count(); ++i) {
                    if (toList->item(i)->data(Qt::UserRole).toString() ==
                        keep) {
                        toList->setCurrentRow(i);
                        break;
                    }
                }
            });
    connect(fromList, &QListWidget::itemSelectionChanged, this, [this]() {
        QListWidgetItem *item = fromList->currentItem();
        fromStation = item != nullptr
                          ? item->data(Qt::UserRole).toString()
                          : QString();
        updateNext1();
    });
    connect(toList, &QListWidget::itemSelectionChanged, this, [this]() {
        QListWidgetItem *item = toList->currentItem();
        toStation = item != nullptr
                        ? item->data(Qt::UserRole).toString()
                        : QString();
        updateNext1();
    });
    connect(next1Button, &QPushButton::clicked, this, [this]() {
        if (transferModeBtn != nullptr && transferModeBtn->isChecked()) {
            transferMode = true;
            refreshTransferPlans();
            gotoPage(6);
        } else if (directModeBtn != nullptr &&
                   directModeBtn->isChecked()) {
            transferMode = false;
            refreshTrains();
            gotoPage(1);
        }
    });
    connect(directModeBtn, &QPushButton::toggled, this,
            [this](bool checked) {
                if (checked) {
                    updateNext1();
                }
            });
    connect(transferModeBtn, &QPushButton::toggled, this,
            [this](bool checked) {
                if (checked) {
                    updateNext1();
                }
            });
    connect(swapBtn, &QPushButton::clicked, this, [this]() {
        QString a = fromStation;
        QString b = toStation;

        if (a.isEmpty() || b.isEmpty() || a == b) {
            return;
        }
        fromSearch->blockSignals(true);
        toSearch->blockSignals(true);
        fromSearch->clear();
        toSearch->clear();
        fromSearch->blockSignals(false);
        toSearch->blockSignals(false);
        fromStation = b;
        toStation = a;
        fillStationList(fromList, QString());
        fillStationList(toList, QString());
        fromList->blockSignals(true);
        toList->blockSignals(true);
        fromList->clearSelection();
        toList->clearSelection();
        for (int i = 0; i < fromList->count(); ++i) {
            if (fromList->item(i)->data(Qt::UserRole).toString() ==
                fromStation) {
                fromList->setCurrentRow(i);
                break;
            }
        }
        for (int i = 0; i < toList->count(); ++i) {
            if (toList->item(i)->data(Qt::UserRole).toString() ==
                toStation) {
                toList->setCurrentRow(i);
                break;
            }
        }
        fromList->blockSignals(false);
        toList->blockSignals(false);
        updateNext1();
    });
}

void TicketWindow::updateNext1()
{
    bool validRoute = !fromStation.isEmpty() && !toStation.isEmpty() &&
                      fromStation != toStation;
    bool direct = directModeBtn != nullptr &&
                  directModeBtn->isChecked();
    bool transfer = transferModeBtn != nullptr &&
                    transferModeBtn->isChecked();

    if (!validRoute) {
        if (directModeBtn != nullptr) {
            directModeBtn->blockSignals(true);
            directModeBtn->setChecked(false);
            directModeBtn->setEnabled(false);
            directModeBtn->blockSignals(false);
        }
        if (transferModeBtn != nullptr) {
            transferModeBtn->blockSignals(true);
            transferModeBtn->setChecked(false);
            transferModeBtn->setEnabled(false);
            transferModeBtn->blockSignals(false);
        }
        direct = false;
        transfer = false;
    } else {
        if (directModeBtn != nullptr) {
            directModeBtn->setEnabled(true);
        }
        if (transferModeBtn != nullptr) {
            transferModeBtn->setEnabled(true);
        }
    }
    next1Button->setEnabled(validRoute && (direct || transfer));
    if (validRoute && direct) {
        next1Button->setText(QStringLiteral("查看直达车次  →"));
    } else if (validRoute && transfer) {
        next1Button->setText(QStringLiteral("查询中转方案  →"));
    } else {
        next1Button->setText(
            QStringLiteral("请先选择行程与出行方式"));
    }
    if (!fromStation.isEmpty() && fromStation == toStation) {
        next1Button->setToolTip(QStringLiteral("出发地和目的地不能相同"));
    } else {
        next1Button->setToolTip(QString());
    }
    if (pickedLabel != nullptr) {
        if (!fromStation.isEmpty() && !toStation.isEmpty()) {
            if (fromStation == toStation) {
                pickedLabel->setText(
                    QStringLiteral("出发地与目的地不能相同，请重新选择"));
            } else {
                pickedLabel->setText(
                    QStringLiteral("已选择行程：%1  →  %2")
                        .arg(fromStation, toStation));
            }
        } else {
            pickedLabel->setText(
                QStringLiteral("请选择出发地与目的地"));
        }
    }
    if (modeHint != nullptr) {
        if (!validRoute) {
            modeHint->setText(
                QStringLiteral("请先选择出发地与目的地，再选择“直达”或“中转”。"));
        } else if (direct) {
            modeHint->setText(
                QStringLiteral("已选【直达】：直接查询经停该区间的车次，"
                               "无需换乘。可点击“中转”切换。"));
        } else if (transfer) {
            modeHint->setText(
                QStringLiteral("已选【中转】：按最短路径绕行过滤、列车时刻衔接"
                               "（等待 15–360 分钟）与多关键字排序优选两程方案。"
                               "可点击“直达”切换。"));
        } else {
            modeHint->setText(
                QStringLiteral("路线已选好，请点击上方醒目的“直达”或“中转”按钮。"));
        }
    }
}

const Train *TicketWindow::selectedTrain() const
{
    if (selectedTrainIndex < 0 || selectedTrainIndex >= state.trains.length) {
        return nullptr;
    }
    return &state.trains.data[selectedTrainIndex];
}

void TicketWindow::buildPage2()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    QLabel *tip = new QLabel();

    QHBoxLayout *top = new QHBoxLayout();
    QPushButton *back = new QPushButton(QStringLiteral("← 重新选择行程"),
                                        page);
    QLabel *route = new QLabel(page);
    route->setObjectName("routeSummary");
    route->setStyleSheet("font-weight:600;color:#1565c0;font-size:15px;");
    top->addWidget(back);
    top->addSpacing(12);
    top->addWidget(route, 1);
    layout->addLayout(top);

    trainTable = new QTableWidget(page);
    trainTable->setColumnCount(6);
    trainTable->setHorizontalHeaderLabels(
        {"车次", "上车站发车", "预计到达", "区间历时", "经停站", "余票"});
    trainTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    trainTable->setSelectionMode(QAbstractItemView::SingleSelection);
    trainTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    trainTable->verticalHeader()->setVisible(false);
    trainTable->horizontalHeader()->setStretchLastSection(true);
    trainTable->setAlternatingRowColors(true);
    layout->addWidget(trainTable, 1);

    routeLabel = new QLabel(page);
    routeLabel->setWordWrap(true);
    routeLabel->setStyleSheet(
        "color:#455a64;background:#eceff1;border-radius:6px;padding:8px;");
    layout->addWidget(routeLabel);

    QHBoxLayout *buttons = new QHBoxLayout();
    tip->setObjectName(QStringLiteral("muted"));
    tip->setText(QStringLiteral("到达时间为所选下车站的预计到达时间。"));
    next2Button = new QPushButton(QStringLiteral("下一步  →"), page);
    next2Button->setObjectName("primary");
    next2Button->setEnabled(false);
    buttons->addWidget(tip);
    buttons->addStretch();
    buttons->addWidget(next2Button);
    layout->addLayout(buttons);
    addScrollablePage(page, 520);

    connect(back, &QPushButton::clicked, this,
            [this]() { gotoPage(0); });
    connect(trainTable, &QTableWidget::itemSelectionChanged, this, [this]() {
        int row = trainTable->currentRow();
        if (row >= 0 && row < trainIndices.size()) {
            selectedTrainIndex = trainIndices[row];
            next2Button->setEnabled(true);
            showTrainsRoute();
        } else {
            selectedTrainIndex = -1;
            next2Button->setEnabled(false);
            routeLabel->clear();
        }
    });
    connect(trainTable, &QTableWidget::cellDoubleClicked, this,
            [this](int, int) {
                refreshTypes();
                gotoPage(2);
            });
    connect(next2Button, &QPushButton::clicked, this, [this]() {
        refreshTypes();
        gotoPage(2);
    });
}

void TicketWindow::refreshTrains()
{
    QLabel *route = findChild<QLabel *>("routeSummary");
    if (route != nullptr) {
        route->setText(QStringLiteral("%1  →  %2").arg(fromStation, toStation));
    }
    std::vector<int> rows;
    std::string fs = fromStation.toStdString();
    std::string ts = toStation.toStdString();

    for (int i = 0; i < state.trains.length; ++i) {
        const Train *t = &state.trains.data[i];
        int fi;
        int ti;
        if (t->stop_count > 0) {
            fi = routeStopIndex(t, fs.c_str());
            ti = routeStopIndex(t, ts.c_str());
            if (fi < 0 || ti < 0 || fi >= ti) {
                continue;
            }
        } else if (strcmp(t->from, fs.c_str()) != 0 ||
                   strcmp(t->to, ts.c_str()) != 0) {
            continue;
        }
        if (segmentFreeSeats(&state, t, fs.c_str(), ts.c_str(), nullptr) <=
            0) {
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
        int freeSeats = segmentFreeSeats(&state, t, fs.c_str(),
                                         ts.c_str(), nullptr);
        QString segDep;
        QString segArr;
        int segDuration = 0;

        segmentTimes(t, fs.c_str(), ts.c_str(), &segDep, &segArr,
                     &segDuration);
        trainIndices.push_back(idx);
        trainTable->setItem(r, 0, readOnlyItem(qs(t->id)));
        trainTable->setItem(r, 1, readOnlyItem(segDep));
        trainTable->setItem(r, 2, readOnlyItem(segArr));
        trainTable->setItem(r, 3,
                            readOnlyItem(QStringLiteral("%1 分钟")
                                             .arg(segDuration)));
        trainTable->setItem(
            r, 4,
            readOnlyItem(QString::number(t->stop_count > 0
                                             ? t->stop_count - 2
                                             : 0)));
        trainTable->setItem(r, 5,
                            readOnlyItem(QString::number(freeSeats)));
        if (freeSeats <= 10) {
            trainTable->item(r, 5)->setForeground(QColor("#ef6c00"));
        } else {
            trainTable->item(r, 5)->setForeground(QColor("#2e7d32"));
        }
    }
    trainTable->resizeColumnsToContents();
    selectedTrainIndex = -1;
    next2Button->setEnabled(false);
    routeLabel->clear();
    routeLabel->setText(rows.empty()
                            ? QStringLiteral("暂无经停该区间且有剩余座位的车次")
                            : QStringLiteral("选择车次后在此显示经停站"));
}

void TicketWindow::showTrainsRoute()
{
    const Train *t = selectedTrain();
    if (t == nullptr) {
        return;
    }
    QStringList stops;
    for (int i = 0; i < t->stop_count; ++i) {
        const char *name = t->stop_station[i];
        if (strcmp(name, fromStation.toUtf8().constData()) == 0 ||
            strcmp(name, toStation.toUtf8().constData()) == 0) {
            stops << QStringLiteral("【%1】").arg(qs(name));
        } else {
            stops << qs(name);
        }
    }
    if (stops.isEmpty()) {
        stops << qs(t->from) << qs(t->to);
    }
    routeLabel->setText(
        QStringLiteral("%1   %2 → %3   经停：%4")
            .arg(qs(t->id), qs(t->depart), qs(t->arrive),
                 stops.join(QStringLiteral(" · "))));
}

QStringList TicketWindow::typesForPrefix(QChar prefix) const
{
    if (prefix == 'G') {
        return {"business", "first_seat", "second_seat"};
    }
    if (prefix == 'D') {
        return {"second_seat", "first_sleeper", "second_sleeper",
                "business"};
    }
    if (prefix == 'C') {
        return {"first_seat", "second_seat"};
    }
    if (prefix == 'K') {
        return {"soft_sleeper", "hard_sleeper", "second_seat"};
    }
    return {};
}

void TicketWindow::buildPage3()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);

    QHBoxLayout *top = new QHBoxLayout();
    QPushButton *back = new QPushButton(QStringLiteral("← 重新选择车次"),
                                        page);
    QLabel *head = new QLabel(page);
    head->setObjectName("typeSummary");
    head->setStyleSheet(
        "font-weight:600;color:#1565c0;font-size:15px;");
    top->addWidget(back);
    top->addSpacing(12);
    top->addWidget(head, 1);
    layout->addLayout(top);

    typeHost = new QWidget(page);
    QVBoxLayout *typesLayout = new QVBoxLayout(typeHost);
    typesLayout->setAlignment(Qt::AlignTop);
    typeGroup = new QButtonGroup(this);
    typeGroup->setExclusive(true);
    layout->addWidget(typeHost, 1);

    QHBoxLayout *buttons = new QHBoxLayout();
    next3Button = new QPushButton(QStringLiteral("下一步  →"), page);
    next3Button->setObjectName("primary");
    next3Button->setEnabled(false);
    buttons->addStretch();
    buttons->addWidget(next3Button);
    layout->addLayout(buttons);
    addScrollablePage(page, 420);

    connect(back, &QPushButton::clicked, this, [this]() {
        gotoPage(transferMode ? 6 : 1);
    });
    connect(next3Button, &QPushButton::clicked, this, [this]() {
        if (transferMode) {
            transferLeg = 0;
            leg1Coach.clear();
            leg1Seat.clear();
            leg2Coach.clear();
            leg2Seat.clear();
        }
        selectedCoachId.clear();
        selectedSeatId.clear();
        refreshSeatPage();
        gotoPage(3);
        formError->clear();
    });
}

void TicketWindow::refreshTypes()
{
    while (QLayoutItem *item = typeHost->layout()->takeAt(0)) {
        if (item->widget() != nullptr) {
            delete item->widget();
        }
        delete item;
    }
    const QList<QAbstractButton *> oldButtons = typeGroup->buttons();
    for (QAbstractButton *b : oldButtons) {
        typeGroup->removeButton(b);
    }
    selectedTypeId.clear();
    selectedTypeName.clear();
    selectedCoachId.clear();
    selectedSeatId.clear();
    next3Button->setEnabled(false);

    QLabel *head = findChild<QLabel *>("typeSummary");
    QVBoxLayout *typesLayout =
        static_cast<QVBoxLayout *>(typeHost->layout());
    bool any = false;

    if (transferMode) {
        if (!hasActivePlan) {
            return;
        }
        const Train *t1 =
            train_index_lookup(&state, activePlan.train1);
        const Train *t2 =
            train_index_lookup(&state, activePlan.train2);

        if (t1 == nullptr || t2 == nullptr) {
            return;
        }
        if (head != nullptr) {
            head->setText(
                QStringLiteral("中转：%1  %2 → %3（%4） + %5  %3 → %6（%7）")
                    .arg(qs(t1->id), fromStation,
                         qs(activePlan.transfer), qs(activePlan.arr1))
                    .arg(qs(t2->id), toStation, qs(activePlan.dep2)));
        }
        QStringList types1 = typesForPrefix(t1->id[0]);
        QStringList types2 = typesForPrefix(t2->id[0]);
        std::string f1 = fromStation.toStdString();
        std::string m = qs(activePlan.transfer).toStdString();
        std::string t = toStation.toStdString();

        for (const QString &typeId : types1) {
            int free1;
            int free2;
            const CoachType *type;
            QString name;
            QRadioButton *radio;

            if (!types2.contains(typeId)) {
                continue;
            }
            free1 = segmentFreeSeats(&state, t1, f1.c_str(), m.c_str(),
                                     typeId.toUtf8().constData());
            free2 = segmentFreeSeats(&state, t2, m.c_str(), t.c_str(),
                                     typeId.toUtf8().constData());
            if (free1 <= 0 || free2 <= 0) {
                continue;
            }
            type = coach_type_find(&state.coach_types,
                                   typeId.toUtf8().constData());
            name = type != nullptr ? qs(type->name) : typeId;
            radio = new QRadioButton(
                QStringLiteral("%1    第一程余票 %2 张 / 第二程余票 %3 张")
                    .arg(name)
                    .arg(free1)
                    .arg(free2),
                typeHost);
            radio->setObjectName(QStringLiteral("typeRadio"));
            radio->setCursor(Qt::PointingHandCursor);
            radio->setProperty("typeId", typeId);
            radio->setProperty("typeName", name);
            typeGroup->addButton(radio);
            typesLayout->addWidget(radio);
            any = true;
            connect(radio, &QRadioButton::toggled, this,
                    [this, radio](bool checked) {
                        if (checked) {
                            selectedTypeId =
                                radio->property("typeId").toString();
                            selectedTypeName =
                                radio->property("typeName").toString();
                            next3Button->setEnabled(true);
                        }
                    });
        }
        if (!any) {
            QLabel *none = new QLabel(
                QStringLiteral("两程暂无共同可售席别，请返回选择其他中转方案。"),
                typeHost);
            none->setObjectName(QStringLiteral("errorText"));
            typesLayout->addWidget(none);
        }
        return;
    }

    const Train *train = selectedTrain();
    if (train == nullptr) {
        return;
    }
    if (head != nullptr) {
        head->setText(QStringLiteral("%1   %2 → %3")
                          .arg(qs(train->id), fromStation, toStation));
    }
    QStringList types = typesForPrefix(train->id[0]);
    std::string fs = fromStation.toStdString();
    std::string ts = toStation.toStdString();

    for (const QString &typeId : types) {
        int freeSeats = segmentFreeSeats(&state, train, fs.c_str(),
                                         ts.c_str(),
                                         typeId.toUtf8().constData());
        if (freeSeats <= 0) {
            continue;
        }
        const CoachType *type = coach_type_find(
            &state.coach_types, typeId.toUtf8().constData());
        QString name = type != nullptr ? qs(type->name) : typeId;
        QRadioButton *radio = new QRadioButton(
            QStringLiteral("%1    余票 %2 张").arg(name).arg(freeSeats),
            typeHost);
        radio->setObjectName(QStringLiteral("typeRadio"));
        radio->setCursor(Qt::PointingHandCursor);
        radio->setProperty("typeId", typeId);
        radio->setProperty("typeName", name);
        typeGroup->addButton(radio);
        typesLayout->addWidget(radio);
        any = true;
        connect(radio, &QRadioButton::toggled, this,
                [this, radio](bool checked) {
                    if (checked) {
                        selectedTypeId =
                            radio->property("typeId").toString();
                        selectedTypeName =
                            radio->property("typeName").toString();
                        next3Button->setEnabled(true);
                    }
                });
    }
    if (!any) {
        QLabel *none = new QLabel(
            QStringLiteral("该区间暂无余票，请返回选择其他车次。"),
            typeHost);
        none->setObjectName(QStringLiteral("errorText"));
        typesLayout->addWidget(none);
    }
}

void TicketWindow::buildSeatPage()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);

    QHBoxLayout *top = new QHBoxLayout();
    QPushButton *back = new QPushButton(
        QStringLiteral("← 重新选择席别"), page);
    back->setObjectName(QStringLiteral("link"));
    back->setCursor(Qt::PointingHandCursor);
    QLabel *head = new QLabel(page);
    head->setObjectName("seatHead");
    head->setStyleSheet(
        "font-weight:600;color:#1565c0;font-size:15px;");
    top->addWidget(back);
    top->addSpacing(12);
    top->addWidget(head, 1);
    layout->addLayout(top);

    QHBoxLayout *body = new QHBoxLayout();
    QGroupBox *coachBox = new QGroupBox(
        QStringLiteral("选择车厢"), page);
    QVBoxLayout *coachLayout = new QVBoxLayout(coachBox);
    coachList = new QListWidget(coachBox);
    coachList->setMaximumWidth(230);
    coachLayout->addWidget(coachList);
    body->addWidget(coachBox);

    QGroupBox *seatBox = new QGroupBox(
        QStringLiteral("选择座位（点击可售座位）"), page);
    QVBoxLayout *seatLayout = new QVBoxLayout(seatBox);
    QHBoxLayout *seatTop = new QHBoxLayout();
    QLabel *legend = new QLabel(
        QStringLiteral("绿色 = 可售    灰色 = 该区间已售    蓝色 = 已选"),
        seatBox);
    legend->setObjectName(QStringLiteral("muted"));
    QPushButton *autoSeatBtn = new QPushButton(
        QStringLiteral("自动选座"), seatBox);
    seatTop->addWidget(legend);
    seatTop->addStretch();
    seatTop->addWidget(autoSeatBtn);
    seatLayout->addLayout(seatTop);
    QScrollArea *scroll = new QScrollArea(seatBox);
    scroll->setWidgetResizable(true);
    seatHost = new QWidget(scroll);
    new QGridLayout(seatHost);
    scroll->setWidget(seatHost);
    seatLayout->addWidget(scroll, 1);
    body->addWidget(seatBox, 1);
    layout->addLayout(body, 1);

    seatSummary = new QLabel(page);
    seatSummary->setWordWrap(true);
    seatSummary->setStyleSheet(
        "font-weight:600;color:#0d47a1;background:#e3f2fd;"
        "border-radius:6px;padding:8px;");
    layout->addWidget(seatSummary);

    QHBoxLayout *buttons = new QHBoxLayout();
    nextSeatButton = new QPushButton(
        QStringLiteral("下一步  →"), page);
    nextSeatButton->setObjectName("primary");
    nextSeatButton->setEnabled(false);
    buttons->addStretch();
    buttons->addWidget(nextSeatButton);
    layout->addLayout(buttons);
    addScrollablePage(page, 560);

    connect(back, &QPushButton::clicked, this,
            [this]() { gotoPage(2); });
    connect(coachList, &QListWidget::currentRowChanged, this,
            [this](int row) {
                if (row >= 0 && row < coachIds.size()) {
                    selectedCoachId = coachIds[row];
                } else {
                    selectedCoachId.clear();
                }
                selectedSeatId.clear();
                refreshSeatGrid();
            });
    connect(nextSeatButton, &QPushButton::clicked, this, [this]() {
        if (transferMode) {
            if (transferLeg == 0) {
                leg1Coach = selectedCoachId;
                leg1Seat = selectedSeatId;
                transferLeg = 1;
                selectedCoachId.clear();
                selectedSeatId.clear();
                refreshSeatPage();
                formError->clear();
                return;
            }
            leg2Coach = selectedCoachId;
            leg2Seat = selectedSeatId;
        }
        gotoPage(4);
        formError->clear();
    });
    connect(autoSeatBtn, &QPushButton::clicked, this, [this]() {
        const Train *train = activeTrain();
        Group *group = train != nullptr
                           ? group_find(state.groups, state.group_count,
                                        train->id)
                           : nullptr;

        if (train == nullptr || group == nullptr) {
            return;
        }
        std::string fs = activeFrom().toStdString();
        std::string ts = activeTo().toStdString();
        for (int ci = 0; ci < coachIds.size(); ++ci) {
            Coach *coach = group_find_coach(
                group, coachIds[ci].toUtf8().constData());

            if (coach == nullptr) {
                continue;
            }
            for (int slot = 0; slot < coach->seats.capacity; ++slot) {
                if (service_seat_available_for_segment(
                        &state, train, coach,
                        coach->seats.slots[slot].id, fs.c_str(),
                        ts.c_str()) != 0) {
                    selectedCoachId = coachIds[ci];
                    selectedSeatId = qs(coach->seats.slots[slot].id);
                    coachList->blockSignals(true);
                    coachList->setCurrentRow(ci);
                    coachList->blockSignals(false);
                    refreshSeatGrid();
                    return;
                }
            }
        }
    });
}

void TicketWindow::refreshSeatPage()
{
    const Train *train = activeTrain();
    QString fsQ = activeFrom();
    QString tsQ = activeTo();

    selectedCoachId.clear();
    selectedSeatId.clear();
    coachIds.clear();
    coachList->blockSignals(true);
    coachList->clear();
    if (train == nullptr) {
        coachList->blockSignals(false);
        refreshSeatGrid();
        return;
    }
    QLabel *head = findChild<QLabel *>("seatHead");
    if (head != nullptr) {
        head->setText(
            QStringLiteral("%1%2   %3 → %4   %5")
                .arg(transferMode
                         ? QStringLiteral("第 %1 程  ").arg(transferLeg + 1)
                         : QString())
                .arg(qs(train->id), fsQ, tsQ, selectedTypeName));
    }
    Group *group = group_find(state.groups, state.group_count,
                              train->id);
    std::string fs = fsQ.toStdString();
    std::string ts = tsQ.toStdString();
    if (group != nullptr) {
        for (Coach *coach = group->head; coach != nullptr;
             coach = coach->next) {
            int available = 0;
            const CoachType *ct =
                coach_type_find(&state.coach_types, coach->type_id);

            if (strcmp(coach->type_id,
                       selectedTypeId.toUtf8().constData()) != 0) {
                continue;
            }
            for (int slot = 0; slot < coach->seats.capacity; ++slot) {
                if (service_seat_available_for_segment(
                        &state, train, coach,
                        coach->seats.slots[slot].id, fs.c_str(),
                        ts.c_str()) != 0) {
                    ++available;
                }
            }
            coachIds.push_back(qs(coach->id));
            coachList->addItem(
                QStringLiteral("%1    %2    可售 %3 / %4")
                    .arg(qs(coach->id),
                         qs(ct != nullptr ? ct->name : coach->type_id))
                    .arg(available)
                    .arg(coach->seats.capacity));
        }
    }
    coachList->blockSignals(false);
    for (int i = 0; i < coachList->count(); ++i) {
        const QString &cid = coachIds[i];
        Group *g = group_find(state.groups, state.group_count,
                              train->id);
        Coach *coach = g != nullptr
                           ? group_find_coach(g, cid.toUtf8().constData())
                           : nullptr;
        int available = 0;

        if (coach != nullptr) {
            for (int slot = 0; slot < coach->seats.capacity; ++slot) {
                if (service_seat_available_for_segment(
                        &state, train, coach,
                        coach->seats.slots[slot].id, fs.c_str(),
                        ts.c_str()) != 0) {
                    ++available;
                }
            }
        }
        if (available > 0) {
            coachList->setCurrentRow(i);
            break;
        }
    }
    if (coachList->currentRow() < 0 && coachList->count() > 0) {
        coachList->setCurrentRow(0);
    }
    refreshSeatGrid();
}

void TicketWindow::refreshSeatGrid()
{
    QGridLayout *grid =
        static_cast<QGridLayout *>(seatHost->layout());
    while (QLayoutItem *item = grid->takeAt(0)) {
        if (item->widget() != nullptr) {
            delete item->widget();
        }
        delete item;
    }
    const Train *train = activeTrain();
    QString fsQ = activeFrom();
    QString tsQ = activeTo();
    Group *group = train != nullptr
                       ? group_find(state.groups, state.group_count,
                                    train->id)
                       : nullptr;
    Coach *coach =
        group != nullptr && !selectedCoachId.isEmpty()
            ? group_find_coach(group,
                               selectedCoachId.toUtf8().constData())
            : nullptr;
    if (train == nullptr || coach == nullptr) {
        QString text = QStringLiteral("请选择车厢");
        if (train != nullptr && coachIds.isEmpty()) {
            text = QStringLiteral("该席别暂无车厢");
        }
        QLabel *empty = new QLabel(text, seatHost);
        empty->setStyleSheet("color:#78909c;padding:20px;");
        grid->addWidget(empty, 0, 0);
        seatSummary->setText(QStringLiteral("请选择车厢与座位"));
        nextSeatButton->setEnabled(false);
        return;
    }
    const CoachType *ct =
        coach_type_find(&state.coach_types, coach->type_id);
    int columns = coach->seats.columns > 0 ? coach->seats.columns : 5;
    int rows = coach->seats.rows > 0 ? coach->seats.rows : 1;
    int aisle = ct != nullptr ? ct->aisle_after : columns;
    int separator = ct != nullptr ? ct->row_separator : 0;
    int gridRow = 0;
    int slot = 0;
    std::string fs = fsQ.toStdString();
    std::string ts = tsQ.toStdString();
    bool hasSelected = false;

    for (int r = 1; r <= rows; ++r) {
        for (int c = 0; c < columns; ++c) {
            int col = c + (c >= aisle ? 2 : 0);
            if (slot >= coach->seats.capacity) {
                break;
            }
            const char *seatId = coach->seats.slots[slot].id;
            bool available = service_seat_available_for_segment(
                                 &state, train, coach, seatId, fs.c_str(),
                                 ts.c_str()) != 0;
            bool isSelected =
                selectedSeatId == qs(seatId);
            QPushButton *button = new QPushButton(qs(seatId), seatHost);
            button->setFixedSize(68, 36);
            button->setEnabled(available);
            if (isSelected) {
                hasSelected = true;
                button->setStyleSheet(
                    "QPushButton{background:#2563eb;color:white;"
                    "border:1px solid #2563eb;border-radius:6px;"
                    "font-weight:700;}");
            } else if (available) {
                button->setStyleSheet(
                    "QPushButton{background:#dcfce7;color:#166534;"
                    "border:1px solid #4ade80;border-radius:6px;"
                    "font-weight:700;}"
                    "QPushButton:hover{background:#bbf7d0;"
                    "border-color:#22c55e;}");
            } else {
                button->setStyleSheet(
                    "QPushButton{background:#e5e7eb;color:#9ca3af;"
                    "border:1px solid #e5e7eb;border-radius:6px;}");
            }
            QString sid = qs(seatId);
            connect(button, &QPushButton::clicked, this,
                    [this, sid]() {
                        selectedSeatId = sid;
                        QTimer::singleShot(0, this,
                                           [this]() { refreshSeatGrid(); });
                    });
            grid->addWidget(button, gridRow, col);
            grid->setColumnMinimumWidth(aisle + 1, 28);
            ++slot;
        }
        ++gridRow;
        if (separator > 0 && r % separator == 0 && r < rows) {
            QLabel *sep = new QLabel(
                QStringLiteral("· · · · · · · · · · · · · ·"),
                seatHost);
            sep->setAlignment(Qt::AlignCenter);
            sep->setStyleSheet("color:#90a4ae;");
            grid->addWidget(sep, gridRow, 0, 1, columns + 2);
            ++gridRow;
        }
    }
    if (!hasSelected) {
        selectedSeatId.clear();
    }
    nextSeatButton->setEnabled(!selectedSeatId.isEmpty());
    if (nextSeatButton != nullptr) {
        if (transferMode) {
            nextSeatButton->setText(
                transferLeg == 0
                    ? QStringLiteral("下一步：第二程选座  →")
                    : QStringLiteral("下一步：填写乘客信息  →"));
        } else {
            nextSeatButton->setText(QStringLiteral("下一步  →"));
        }
    }
    {
        QString legPrefix =
            transferMode
                ? QStringLiteral("第 %1 程  ").arg(transferLeg + 1)
                : QString();

        if (selectedSeatId.isEmpty()) {
            seatSummary->setText(
                QStringLiteral("%1%2  %3 → %4   %5   %6　请选择座位")
                    .arg(legPrefix, qs(train->id), fsQ, tsQ,
                         selectedTypeName, selectedCoachId));
        } else {
            seatSummary->setText(
                QStringLiteral("%1%2  %3 → %4   %5   %6 / %7　已选座位：%8")
                    .arg(legPrefix, qs(train->id), fsQ, tsQ,
                         selectedTypeName, selectedCoachId,
                         qs(ct != nullptr ? ct->name : coach->type_id),
                         selectedSeatId));
        }
    }
}

const Train *TicketWindow::activeTrain() const
{
    if (!transferMode || !hasActivePlan) {
        return selectedTrain();
    }
    const char *id = transferLeg == 0 ? activePlan.train1
                                      : activePlan.train2;

    return train_index_lookup(&state, id);
}

QString TicketWindow::activeFrom() const
{
    if (!transferMode || !hasActivePlan) {
        return fromStation;
    }
    return transferLeg == 0 ? fromStation : qs(activePlan.transfer);
}

QString TicketWindow::activeTo() const
{
    if (!transferMode || !hasActivePlan) {
        return toStation;
    }
    return transferLeg == 0 ? qs(activePlan.transfer) : toStation;
}

void TicketWindow::buildTransferPage()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->setSpacing(10);

    QHBoxLayout *top = new QHBoxLayout();
    QPushButton *back = new QPushButton(
        QStringLiteral("← 重新选择行程"), page);
    back->setObjectName(QStringLiteral("link"));
    back->setCursor(Qt::PointingHandCursor);
    transferSummary = new QLabel(page);
    transferSummary->setObjectName(QStringLiteral("sectionTitle"));
    top->addWidget(back);
    top->addSpacing(10);
    top->addWidget(transferSummary, 1);
    layout->addLayout(top);

    QHBoxLayout *sortRow = new QHBoxLayout();
    sortRow->addWidget(new QLabel(QStringLiteral("优选排序："), page));
    transferSortCombo = new QComboBox(page);
    transferSortCombo->addItem(
        QStringLiteral("预计到达最早（综合优选）"), 0);
    transferSortCombo->addItem(QStringLiteral("总历时最短"), 1);
    transferSortCombo->addItem(QStringLiteral("换乘等待最短"), 2);
    transferSortCombo->addItem(QStringLiteral("出发时间最早"), 3);
    sortRow->addWidget(transferSortCombo);
    QLabel *hint = new QLabel(
        QStringLiteral("算法：最短路径绕行过滤 + 列车时刻衔接（换乘 ≥15 分钟）+ 多关键字排序"),
        page);
    hint->setObjectName(QStringLiteral("muted"));
    sortRow->addSpacing(10);
    sortRow->addWidget(hint, 1);
    layout->addLayout(sortRow);

    transferTable = new QTableWidget(page);
    transferTable->setColumnCount(9);
    transferTable->setHorizontalHeaderLabels(
        {"第一程", "上车站发车", "到达中转", "中转站", "等待",
         "第二程", "中转发车", "预计到达", "总历时"});
    transferTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    transferTable->setSelectionMode(QAbstractItemView::SingleSelection);
    transferTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    transferTable->verticalHeader()->setVisible(false);
    transferTable->horizontalHeader()->setStretchLastSection(true);
    transferTable->setAlternatingRowColors(true);
    layout->addWidget(transferTable, 1);

    transferDetail = new QLabel(page);
    transferDetail->setObjectName(QStringLiteral("previewBox"));
    transferDetail->setWordWrap(true);
    transferDetail->setMinimumHeight(64);
    layout->addWidget(transferDetail);

    QHBoxLayout *buttons = new QHBoxLayout();
    nextTransferButton = new QPushButton(
        QStringLiteral("选择席别  →"), page);
    nextTransferButton->setObjectName(QStringLiteral("primary"));
    nextTransferButton->setEnabled(false);
    buttons->addStretch();
    buttons->addWidget(nextTransferButton);
    layout->addLayout(buttons);
    addScrollablePage(page, 540);

    connect(back, &QPushButton::clicked, this,
            [this]() { gotoPage(0); });
    connect(transferSortCombo,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { refreshTransferPlans(); });
    connect(transferTable, &QTableWidget::itemSelectionChanged, this,
            [this]() { selectTransferPlan(); });
    connect(transferTable, &QTableWidget::cellDoubleClicked, this,
            [this](int, int) {
                if (nextTransferButton->isEnabled()) {
                    transferLeg = 0;
                    leg1Coach.clear();
                    leg1Seat.clear();
                    leg2Coach.clear();
                    leg2Seat.clear();
                    selectedCoachId.clear();
                    selectedSeatId.clear();
                    refreshTypes();
                    gotoPage(2);
                }
            });
    connect(nextTransferButton, &QPushButton::clicked, this, [this]() {
        transferLeg = 0;
        leg1Coach.clear();
        leg1Seat.clear();
        leg2Coach.clear();
        leg2Seat.clear();
        selectedCoachId.clear();
        selectedSeatId.clear();
        refreshTypes();
        gotoPage(2);
    });
}

void TicketWindow::refreshTransferPlans()
{
    if (transferTable == nullptr) {
        return;
    }
    int sortMode = transferSortCombo != nullptr
                       ? transferSortCombo->currentData().toInt()
                       : 0;
    TransferPlan plans[MAX_TRANSFER_PLANS];
    int count = 0;
    RailsysError error;

    transferPlans.clear();
    hasActivePlan = false;
    transferTable->setRowCount(0);
    if (transferSummary != nullptr) {
        transferSummary->setText(
            QStringLiteral("%1  →  %2   中转优选")
                .arg(fromStation, toStation));
    }
    if (service_find_transfer_plans(
            &state, fromStation.toUtf8().constData(),
            toStation.toUtf8().constData(), sortMode, plans,
            MAX_TRANSFER_PLANS, &count, &error) != 0) {
        transferDetail->setText(qs(error.message));
        nextTransferButton->setEnabled(false);
        return;
    }
    for (int i = 0; i < count; ++i) {
        transferPlans.push_back(plans[i]);
    }
    if (transferSummary != nullptr) {
        transferSummary->setText(
            QStringLiteral("%1  →  %2   中转优选（共 %3 个可行方案）")
                .arg(fromStation, toStation)
                .arg(transferPlans.size()));
    }
    transferTable->setRowCount(transferPlans.size());
    for (int r = 0; r < transferPlans.size(); ++r) {
        const TransferPlan &p = transferPlans[r];
        int hours = p.duration_minutes / 60;
        int mins = p.duration_minutes % 60;

        transferTable->setItem(r, 0, readOnlyItem(qs(p.train1)));
        transferTable->setItem(
            r, 1, readOnlyItem(timeWithDayText(p.dep1, p.dep1_abs)));
        transferTable->setItem(
            r, 2, readOnlyItem(timeWithDayText(p.arr1, p.arr1_abs)));
        transferTable->setItem(r, 3, readOnlyItem(qs(p.transfer)));
        transferTable->setItem(
            r, 4,
            readOnlyItem(QStringLiteral("%1 分钟").arg(p.wait_minutes)));
        transferTable->setItem(r, 5, readOnlyItem(qs(p.train2)));
        transferTable->setItem(
            r, 6, readOnlyItem(timeWithDayText(p.dep2, p.dep2_abs)));
        QTableWidgetItem *arrItem = readOnlyItem(
            timeWithDayText(p.arr2, p.arr2_abs));

        arrItem->setForeground(QColor("#15803d"));
        arrItem->setFont(QFont(QString(), -1, QFont::Bold));
        transferTable->setItem(r, 7, arrItem);
        transferTable->setItem(
            r, 8,
            readOnlyItem(QStringLiteral("%1 小时 %2 分")
                             .arg(hours)
                             .arg(mins)));
    }
    transferTable->resizeColumnsToContents();
    transferTable->setColumnWidth(8, 130);
    if (transferPlans.isEmpty()) {
        transferDetail->setText(
            QStringLiteral("暂无满足换乘时间衔接（等待 15–360 分钟）且有"
                           "余票的中转方案，请更换起终点或选择直达。"));
        nextTransferButton->setEnabled(false);
    } else {
        transferTable->selectRow(0);
        selectTransferPlan();
    }
}

void TicketWindow::selectTransferPlan()
{
    int row = transferTable->currentRow();

    if (row < 0 || row >= transferPlans.size()) {
        hasActivePlan = false;
        nextTransferButton->setEnabled(false);
        transferDetail->setText(QStringLiteral("请选择一个中转方案"));
        return;
    }
    activePlan = transferPlans[row];
    hasActivePlan = true;
    nextTransferButton->setEnabled(true);
    transferDetail->setText(
        QStringLiteral("方案 %1：第一程 %2  %3 %4 → %5 %6；"
                       "中转停留 %7 分钟；第二程 %8  %9 %10 → %11 %12；"
                       "总历时 %13 小时 %14 分；路径绕行 %15 km；"
                       "两程余票 %16 / %17 张")
            .arg(row + 1)
            .arg(qs(activePlan.train1), qs(activePlan.from),
                 timeWithDayText(activePlan.dep1, activePlan.dep1_abs),
                 qs(activePlan.transfer),
                 timeWithDayText(activePlan.arr1, activePlan.arr1_abs))
            .arg(activePlan.wait_minutes)
            .arg(qs(activePlan.train2), qs(activePlan.transfer),
                 timeWithDayText(activePlan.dep2, activePlan.dep2_abs),
                 qs(activePlan.to),
                 timeWithDayText(activePlan.arr2, activePlan.arr2_abs))
            .arg(activePlan.duration_minutes / 60)
            .arg(activePlan.duration_minutes % 60)
            .arg(activePlan.detour_km)
            .arg(activePlan.free_seats1)
            .arg(activePlan.free_seats2));
}

void TicketWindow::buildPage4()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);

    QHBoxLayout *top = new QHBoxLayout();
    QPushButton *back = new QPushButton(QStringLiteral("← 重新选择席别"),
                                        page);
    QLabel *head = new QLabel(page);
    head->setObjectName("formSummary");
    head->setStyleSheet(
        "font-weight:600;color:#1565c0;font-size:15px;");
    top->addWidget(back);
    top->addSpacing(12);
    top->addWidget(head, 1);
    layout->addLayout(top);

    QGroupBox *form = new QGroupBox(QStringLiteral("乘客信息"), page);
    QFormLayout *formLayout = new QFormLayout(form);
    formLayout->setSpacing(12);
    nameEdit = new QLineEdit(form);
    idEdit = new QLineEdit(form);
    phoneEdit = new QLineEdit(form);
    emailEdit = new QLineEdit(form);
    nameEdit->setPlaceholderText(QStringLiteral("请输入姓名"));
    idEdit->setPlaceholderText(QStringLiteral("18 位身份证号码"));
    phoneEdit->setPlaceholderText(QStringLiteral("11 位手机号码（选填）"));
    emailEdit->setPlaceholderText(
        QStringLiteral("name@example.com（选填）"));
    formLayout->addRow(QStringLiteral("姓名 *"), nameEdit);
    formLayout->addRow(QStringLiteral("身份证号码 *"), idEdit);
    formLayout->addRow(QStringLiteral("手机号码"), phoneEdit);
    formLayout->addRow(QStringLiteral("电子邮箱"), emailEdit);
    formError = new QLabel(form);
    formError->setStyleSheet("color:#c62828;font-weight:600;");
    formError->setWordWrap(true);
    formLayout->addRow(formError);
    formLayout->addRow(new QLabel(
        QStringLiteral("提示：身份证号码须 18 位；手机与邮箱至少填写一项；"
                       "手机 11 位、邮箱格式须正确。"),
        form));
    layout->addWidget(form);

    QHBoxLayout *buttons = new QHBoxLayout();
    QPushButton *submit = new QPushButton(
        QStringLiteral("确认购票"), page);
    submit->setObjectName("primary");
    submit->setMinimumWidth(140);
    buttons->addStretch();
    buttons->addWidget(submit);
    layout->addLayout(buttons);
    layout->addStretch();
    addScrollablePage(page, 520);

    connect(back, &QPushButton::clicked, this,
            [this]() { gotoPage(transferMode ? 2 : 3); });
    connect(submit, &QPushButton::clicked, this,
            [this]() { submitPurchase(); });
}

void TicketWindow::submitPurchase()
{
    RailsysError error;
    const Train *train = nullptr;
    QString name = nameEdit->text().trimmed();
    QString idNumber = idEdit->text().trimmed();
    QString phone = phoneEdit->text().trimmed();
    QString email = emailEdit->text().trimmed();

    formError->clear();
    if (!transferMode) {
        train = selectedTrain();
        if (train == nullptr) {
            formError->setText(QStringLiteral("请先选择车次"));
            return;
        }
    }
    if (name.isEmpty()) {
        formError->setText(QStringLiteral("姓名不能为空"));
        nameEdit->setFocus();
        return;
    }
    if (passenger_validate_id(idNumber.toUtf8().constData(), &error) !=
        0) {
        formError->setText(qs(error.message));
        idEdit->setFocus();
        return;
    }
    if (phone.isEmpty() && email.isEmpty()) {
        formError->setText(QStringLiteral("请至少填写手机号码或电子邮箱"));
        phoneEdit->setFocus();
        return;
    }
    if (!phone.isEmpty() &&
        passenger_validate_phone(phone.toUtf8().constData(), &error) !=
            0) {
        formError->setText(qs(error.message));
        phoneEdit->setFocus();
        return;
    }
    if (!email.isEmpty() &&
        passenger_validate_email(email.toUtf8().constData(), &error) !=
            0) {
        formError->setText(qs(error.message));
        emailEdit->setFocus();
        return;
    }

    if (transferMode) {
        if (!hasActivePlan) {
            formError->setText(QStringLiteral("请先选择中转方案"));
            return;
        }
        {
        const Train *t1 =
            train_index_lookup(&state, activePlan.train1);
        const Train *t2 =
            train_index_lookup(&state, activePlan.train2);
        Group *g1 = t1 != nullptr
                        ? group_find(state.groups, state.group_count,
                                     t1->id)
                        : nullptr;
        Group *g2 = t2 != nullptr
                        ? group_find(state.groups, state.group_count,
                                     t2->id)
                        : nullptr;
        Coach *c1 = g1 != nullptr && !leg1Coach.isEmpty()
                        ? group_find_coach(
                              g1, leg1Coach.toUtf8().constData())
                        : nullptr;
        Coach *c2 = g2 != nullptr && !leg2Coach.isEmpty()
                        ? group_find_coach(
                              g2, leg2Coach.toUtf8().constData())
                        : nullptr;

        if (!hasActivePlan || selectedTypeId.isEmpty() ||
            leg1Coach.isEmpty() || leg1Seat.isEmpty() ||
            leg2Coach.isEmpty() || leg2Seat.isEmpty()) {
            formError->setText(
                QStringLiteral("请完成两程的车厢与座位选择"));
            return;
        }
        if (t1 == nullptr || t2 == nullptr || c1 == nullptr ||
            c2 == nullptr) {
            formError->setText(QStringLiteral("车次或车厢数据已变化，请重新选择方案"));
            return;
        }
        if (service_seat_available_for_segment(
                &state, t1, c1, leg1Seat.toUtf8().constData(),
                fromStation.toUtf8().constData(),
                qs(activePlan.transfer).toUtf8().constData()) == 0 ||
            service_seat_available_for_segment(
                &state, t2, c2, leg2Seat.toUtf8().constData(),
                qs(activePlan.transfer).toUtf8().constData(),
                toStation.toUtf8().constData()) == 0) {
            formError->setText(
                QStringLiteral("所选座位已不可售，请返回重新选座"));
            return;
        }
        QString summary =
            QStringLiteral("【中转方案】\n"
                           "第一程：%1  %2 → %3  %4 → %5\n"
                           "中转站：%6    停留 %7 分钟\n"
                           "第二程：%8  %3 → %9  %10 → %11\n"
                           "预计到达：%12    总历时：%13 小时 %14 分\n"
                           "席别：%15\n"
                           "第一程车厢/座位：%16 / %17\n"
                           "第二程车厢/座位：%18 / %19\n"
                           "姓名：%20    身份证号码：%21\n"
                           "手机号码：%22    电子邮箱：%23\n\n"
                           "确认购买两程车票并出票？")
                .arg(qs(t1->id), fromStation,
                     qs(activePlan.transfer),
                     timeWithDayText(activePlan.dep1,
                                     activePlan.dep1_abs),
                     timeWithDayText(activePlan.arr1,
                                     activePlan.arr1_abs))
                .arg(qs(activePlan.transfer))
                .arg(activePlan.wait_minutes)
                .arg(qs(t2->id), toStation,
                     timeWithDayText(activePlan.dep2,
                                     activePlan.dep2_abs),
                     timeWithDayText(activePlan.arr2,
                                     activePlan.arr2_abs))
                .arg(timeWithDayText(activePlan.arr2,
                                     activePlan.arr2_abs))
                .arg(activePlan.duration_minutes / 60)
                .arg(activePlan.duration_minutes % 60)
                .arg(selectedTypeName, leg1Coach, leg1Seat, leg2Coach,
                     leg2Seat)
                .arg(name, idNumber,
                     phone.isEmpty() ? QStringLiteral("(未填写)") : phone,
                     email.isEmpty() ? QStringLiteral("(未填写)") : email);
        if (QMessageBox::question(this, QStringLiteral("确认中转购票信息"),
                                  summary) != QMessageBox::Yes) {
            return;
        }
        char coachOut[16];
        char seatOut[8];

        if (service_passenger_purchase_seat(
                &state, t1->id,
                selectedTypeId.toUtf8().constData(),
                fromStation.toUtf8().constData(),
                qs(activePlan.transfer).toUtf8().constData(),
                name.toUtf8().constData(),
                idNumber.toUtf8().constData(),
                phone.isEmpty() ? nullptr
                                : phone.toUtf8().constData(),
                email.isEmpty() ? nullptr
                                : email.toUtf8().constData(),
                leg1Coach.toUtf8().constData(),
                leg1Seat.toUtf8().constData(), coachOut,
                sizeof(coachOut), seatOut, sizeof(seatOut),
                &error) != 0) {
            QMessageBox::warning(this, QStringLiteral("第一程购票失败"),
                                 qs(error.message));
            return;
        }
        if (service_passenger_purchase_seat(
                &state, t2->id,
                selectedTypeId.toUtf8().constData(),
                qs(activePlan.transfer).toUtf8().constData(),
                toStation.toUtf8().constData(),
                name.toUtf8().constData(),
                idNumber.toUtf8().constData(),
                phone.isEmpty() ? nullptr
                                : phone.toUtf8().constData(),
                email.isEmpty() ? nullptr
                                : email.toUtf8().constData(),
                leg2Coach.toUtf8().constData(),
                leg2Seat.toUtf8().constData(), coachOut,
                sizeof(coachOut), seatOut, sizeof(seatOut),
                &error) != 0) {
            QMessageBox::warning(
                this, QStringLiteral("第二程购票失败"),
                QStringLiteral("第一程已出票，第二程出票失败：%1")
                    .arg(qs(error.message)));
            return;
        }
        successLabel->setText(
            QStringLiteral("中转出票成功（共 2 张）\n\n"
                           "第一程：%1    %2 → %3\n"
                           "上车站发车：%4    到达中转：%5\n"
                           "第二程：%6    %3 → %7\n"
                           "中转发车：%8    预计到达：%9\n"
                           "中转站：%3    停留 %10 分钟    总历时 %11 小时 %12 分\n"
                           "席别：%13\n"
                           "第一程：%14 / %15    第二程：%16 / %17\n"
                           "姓名：%18\n身份证号码：%19\n"
                           "手机号码：%20\n电子邮箱：%21\n\n"
                           "请保管好两程票据信息，祝您旅途愉快！")
                .arg(qs(t1->id), fromStation,
                     qs(activePlan.transfer),
                     timeWithDayText(activePlan.dep1,
                                     activePlan.dep1_abs),
                     timeWithDayText(activePlan.arr1,
                                     activePlan.arr1_abs))
                .arg(qs(t2->id), toStation,
                     timeWithDayText(activePlan.dep2,
                                     activePlan.dep2_abs),
                     timeWithDayText(activePlan.arr2,
                                     activePlan.arr2_abs))
                .arg(activePlan.wait_minutes)
                .arg(activePlan.duration_minutes / 60)
                .arg(activePlan.duration_minutes % 60)
                .arg(selectedTypeName, leg1Coach, leg1Seat, leg2Coach,
                     leg2Seat, name, idNumber,
                     phone.isEmpty() ? QStringLiteral("(未填写)") : phone,
                     email.isEmpty() ? QStringLiteral("(未填写)") : email));
        gotoPage(5);
        return;
        }
    }

    if (selectedCoachId.isEmpty() || selectedSeatId.isEmpty()) {
        formError->setText(QStringLiteral("请先选择车厢和座位"));
        return;
    }
    QString segDep;
    QString segArr;
    int segDuration = 0;

    segmentTimes(train, fromStation.toUtf8().constData(),
                 toStation.toUtf8().constData(), &segDep, &segArr,
                 &segDuration);
    QString summary =
        QStringLiteral("车次：%1\n区间：%2 → %3\n预计到达：%4\n"
                       "席别：%5  车厢：%6  座位：%7\n"
                       "姓名：%8\n身份证号码：%9\n手机号码：%10\n电子邮箱：%11\n\n"
                       "确认购票并出票？")
            .arg(qs(train->id), fromStation, toStation, segArr,
                 selectedTypeName, selectedCoachId, selectedSeatId,
                 name, idNumber,
                 phone.isEmpty() ? QStringLiteral("(未填写)") : phone,
                 email.isEmpty() ? QStringLiteral("(未填写)") : email);
    if (QMessageBox::question(this, QStringLiteral("确认购票信息"),
                              summary) != QMessageBox::Yes) {
        return;
    }
    char coach[16];
    char seat[8];
    if (service_passenger_purchase_seat(
            &state, train->id,
            selectedTypeId.toUtf8().constData(),
            fromStation.toUtf8().constData(),
            toStation.toUtf8().constData(),
            name.toUtf8().constData(),
            idNumber.toUtf8().constData(),
            phone.isEmpty() ? nullptr : phone.toUtf8().constData(),
            email.isEmpty() ? nullptr : email.toUtf8().constData(),
            selectedCoachId.toUtf8().constData(),
            selectedSeatId.toUtf8().constData(),
            coach, sizeof(coach), seat, sizeof(seat), &error) != 0) {
        QMessageBox::warning(this, QStringLiteral("购票失败"),
                             qs(error.message));
        return;
    }
    successLabel->setText(
        QStringLiteral("出票成功\n\n"
                       "车次：%1    %2 → %3\n"
                       "上车站发车：%11    预计到达：%4\n"
                       "席别：%5\n"
                       "车厢号：%6    座位号：%7\n"
                       "姓名：%8\n"
                       "身份证号码：%9\n"
                       "手机号码：%10\n"
                       "电子邮箱：%12\n\n"
                       "请保管好票据信息，祝您旅途愉快！")
            .arg(qs(train->id), fromStation, toStation, segArr,
                 selectedTypeName, qs(coach), qs(seat), name, idNumber,
                 phone.isEmpty() ? QStringLiteral("(未填写)") : phone,
                 segDep,
                 email.isEmpty() ? QStringLiteral("(未填写)") : email));
    // 刷新当前状态，保持页面数据最新
    gotoPage(5);
}

void TicketWindow::buildPage5()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setAlignment(Qt::AlignCenter);
    successLabel = new QLabel(page);
    successLabel->setAlignment(Qt::AlignCenter);
    successLabel->setObjectName(QStringLiteral("successCard"));
    layout->addWidget(successLabel, 0, Qt::AlignCenter);
    QHBoxLayout *buttons = new QHBoxLayout();
    QPushButton *again = new QPushButton(QStringLiteral("继续购票"), page);
    again->setObjectName("primary");
    QPushButton *close = new QPushButton(QStringLiteral("关闭"), page);
    buttons->addStretch();
    buttons->addWidget(again);
    buttons->addWidget(close);
    buttons->addStretch();
    layout->addLayout(buttons);
    addScrollablePage(page, 440);

    connect(again, &QPushButton::clicked, this, [this]() {
        char today[DATE_TEXT];
        RailsysError error;
        date_today(today);
        railsys_state_destroy(&state);
        railsys_state_init(&state);
        if (railsys_state_load_date(&state, today, &error) == 0) {
            loaded = true;
            dateText = qs(today);
            resetFlow();
        }
    });
    connect(close, &QPushButton::clicked, this,
            [this]() { this->close(); });
}
