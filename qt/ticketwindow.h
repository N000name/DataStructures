#ifndef RAILSYS_QT_TICKETWINDOW_H
#define RAILSYS_QT_TICKETWINDOW_H

#include "common.h"

#include <QMainWindow>
#include <QVector>
#include <QStringList>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QButtonGroup;
class QRadioButton;
class QComboBox;
class QDateEdit;

class TicketWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit TicketWindow(QWidget *parent = nullptr);
    ~TicketWindow() override;

    void reload();
    void reloadDate(const QString &date);

private:
    RailsysState state;
    bool loaded = false;
    QString dateText;

    QStackedWidget *stack = nullptr;
    QLabel *stepLabel = nullptr;
    QDateEdit *dateEdit = nullptr;
    bool updatingDate = false;
    QLabel *stepPills[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
    QPushButton *directModeBtn = nullptr;
    QPushButton *transferModeBtn = nullptr;
    QLabel *modeHint = nullptr;
    QLabel *routeLabel = nullptr;
    QLabel *pickedLabel = nullptr;

    // 第 1 页
    QLineEdit *fromSearch = nullptr;
    QLineEdit *toSearch = nullptr;
    QListWidget *fromList = nullptr;
    QListWidget *toList = nullptr;
    QPushButton *next1Button = nullptr;
    QString fromStation;
    QString toStation;

    // 第 2 页（直达） / 中转方案页
    QTableWidget *transferTable = nullptr;
    QComboBox *transferSortCombo = nullptr;
    QLabel *transferSummary = nullptr;
    QLabel *transferDetail = nullptr;
    QPushButton *nextTransferButton = nullptr;
    QVector<TransferPlan> transferPlans;
    bool transferMode = false;
    bool hasActivePlan = false;
    TransferPlan activePlan;
    int transferLeg = 0;
    QString leg1Coach;
    QString leg1Seat;
    QString leg2Coach;
    QString leg2Seat;

    QTableWidget *trainTable = nullptr;
    QVector<int> trainIndices;
    QPushButton *next2Button = nullptr;

    // 第 3 页
    QButtonGroup *typeGroup = nullptr;
    QWidget *typeHost = nullptr;
    QPushButton *next3Button = nullptr;
    QString selectedTypeId;
    QString selectedTypeName;

    // 第 4 页：选择车厢与座位
    QListWidget *coachList = nullptr;
    QWidget *seatHost = nullptr;
    QLabel *seatSummary = nullptr;
    QPushButton *nextSeatButton = nullptr;
    QString selectedCoachId;
    QString selectedSeatId;
    QVector<QString> coachIds;

    // 第 5 页
    QLineEdit *nameEdit = nullptr;
    QLineEdit *idEdit = nullptr;
    QLineEdit *phoneEdit = nullptr;
    QLineEdit *emailEdit = nullptr;
    QLabel *formError = nullptr;

    // 第 6 页
    QLabel *successLabel = nullptr;

    int selectedTrainIndex = -1;

    void buildPage1();
    void buildPage2();
    void buildPage3();
    void buildSeatPage();
    void buildTransferPage();
    void buildPage4();
    void buildPage5();
    void fillStationList(QListWidget *list, const QString &filter);
    void updateNext1();
    void refreshTrains();
    void refreshTypes();
    void refreshTransferPlans();
    void selectTransferPlan();
    const Train *activeTrain() const;
    QString activeFrom() const;
    QString activeTo() const;
    void refreshSeatPage();
    void refreshSeatGrid();
    void submitPurchase();
    void resetFlow();
    void changeTicketDate(int days);
    void gotoPage(int index);
    void setStepText(const QString &text);
    void updateStepper(int currentPage);
    void addScrollablePage(QWidget *page, int minHeight);
    void showTrainsRoute();
    const Train *selectedTrain() const;
    QStringList typesForPrefix(QChar prefix) const;
};

#endif
