#ifndef RAILSYS_QT_ADMINWINDOW_H
#define RAILSYS_QT_ADMINWINDOW_H

#include "common.h"

#include <QMainWindow>
#include <QVector>

class QLabel;
class QLineEdit;
class QTabWidget;
class QTableWidget;
class QComboBox;
class QDateEdit;
class QEvent;
class QPushButton;
class TrainDiagramWidget;

class AdminWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit AdminWindow(QWidget *parent = nullptr);
    ~AdminWindow() override;

protected:
    void changeEvent(QEvent *event) override;

private:
    RailsysState state;
    bool loaded = false;
    QString currentDate;

    QDateEdit *dateEdit = nullptr;
    QLabel *heroSub = nullptr;
    QLabel *summaryLabel = nullptr;
    bool updatingDate = false;
    QTabWidget *tabs = nullptr;

    // 车次
    QTableWidget *trainTable = nullptr;
    QLineEdit *trainFromEdit = nullptr;
    QLineEdit *trainToEdit = nullptr;
    QLineEdit *trainIdEdit = nullptr;
    QVector<int> trainIndices;

    // 列车
    QTableWidget *templateTable = nullptr;
    QLineEdit *templateIdFilterEdit = nullptr;
    QLineEdit *templateStationFilterEdit = nullptr;
    QLineEdit *templateStatusFilterEdit = nullptr;
    QLineEdit *templateRouteFilterEdit = nullptr;
    QComboBox *templateTypeCombo = nullptr;
    QComboBox *templateStatusCombo = nullptr;
    QComboBox *templateFormationCombo = nullptr;
    QComboBox *templateSourceCombo = nullptr;
    QLabel *templateCountLabel = nullptr;
    QVector<int> templateIndices;

    // 路线
    QTableWidget *routeTable = nullptr;
    QLineEdit *routeIdFilterEdit = nullptr;
    QLineEdit *routeNameFilterEdit = nullptr;
    QLineEdit *routeFromFilterEdit = nullptr;
    QLineEdit *routeToFilterEdit = nullptr;
    QLineEdit *routeStopsFilterEdit = nullptr;
    QComboBox *routeFilterCombo = nullptr;
    QComboBox *routeStatusCombo = nullptr;
    QComboBox *routeFromGradeCombo = nullptr;
    QComboBox *routeToGradeCombo = nullptr;
    QLabel *routeCountLabel = nullptr;
    QVector<int> routeIndices;

    // 运行图
    QComboBox *diagramLineCombo = nullptr;
    TrainDiagramWidget *diagram = nullptr;
    QLabel *diagramInfo = nullptr;

    // 站点
    QTableWidget *stationTable = nullptr;
    QLineEdit *stationSearchEdit = nullptr;
    QVector<int> stationIndices;

    // 编组
    QLineEdit *groupSearchEdit = nullptr;
    QTableWidget *groupTable = nullptr;
    QVector<int> groupIndices;
    QTableWidget *coachTable = nullptr;
    int currentGroupIndex = -1;

    // 乘客
    QComboBox *passengerGroupCombo = nullptr;
    QLineEdit *passengerSearchEdit = nullptr;
    QTableWidget *passengerTable = nullptr;

    void reloadDate(const QString &date);
    void refreshAll();
    void refreshHeader();
    void refreshTrains();
    void refreshTemplates();
    void refreshRoutes();
    void refreshDiagram();
    void refreshStations();
    void refreshGroups();
    void refreshCoaches();
    void refreshPassengers();

    void changeDate(int days);
    void goToday();

    void createTemplate();
    void runTemplateOnRoute();
    void configureFormation();
    void createRoute();
    void dispatchRoute();
    void viewRoute();
    void deleteRoute();
    void deleteTemplate();
    void showTemplateRoute();
    void showTrainRoute();
    void editTrip();
    void deleteTrain();

    void createGroup();
    void addCoach();
    void popCoach();
    void changeCoachType();
    void clearCoachSeats();
    void showSeatMap();

    bool setupFormationForTrain(const QString &trainId);
    void showMessage(const QString &text, bool error = false);
    const Train *selectedTrain() const;
    const Train *selectedTemplate() const;
    const Group *selectedGroup() const;
    const Coach *selectedCoach() const;
    const Passenger *selectedPassenger() const;
};

#endif
