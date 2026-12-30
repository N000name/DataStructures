#include "adminwindow.h"
#include "ticketwindow.h"
#include "theme.h"

#include <QApplication>
#include <QDialog>
#include <QEventLoop>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QDateEdit>
#include <QTabWidget>
#include <QTimer>
#include <QThread>
#include <QVBoxLayout>

namespace {

class ModeCard : public QFrame
{
public:
    ModeCard(const QString &title, const QString &desc,
             const QString &buttonText, const QString &buttonStyle,
             QWidget *parent = nullptr)
        : QFrame(parent)
    {
        setObjectName(QStringLiteral("modeCard"));
        QVBoxLayout *layout = new QVBoxLayout(this);
        layout->setContentsMargins(22, 20, 22, 20);
        layout->setSpacing(6);
        QLabel *titleLabel = new QLabel(title, this);
        titleLabel->setObjectName(QStringLiteral("modeCardTitle"));
        QLabel *descLabel = new QLabel(desc, this);
        descLabel->setObjectName(QStringLiteral("modeCardDesc"));
        descLabel->setWordWrap(true);
        button = new QPushButton(buttonText, this);
        button->setObjectName(buttonStyle);
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumHeight(40);
        layout->addWidget(titleLabel);
        layout->addWidget(descLabel);
        layout->addSpacing(10);
        layout->addWidget(button);
    }

    QPushButton *button = nullptr;
};

class ModeDialog : public QDialog
{
public:
    explicit ModeDialog(QWidget *parent = nullptr) : QDialog(parent)
    {
        setObjectName(QStringLiteral("modeDialog"));
        setWindowTitle(QStringLiteral("railsys 铁路客运系统"));
        setFixedSize(720, 460);
        QVBoxLayout *layout = new QVBoxLayout(this);
        layout->setContentsMargins(46, 38, 46, 30);
        layout->setSpacing(10);

        QLabel *title = new QLabel(
            QStringLiteral("railsys 铁路客运系统"), this);
        title->setObjectName(QStringLiteral("modeTitle"));
        title->setAlignment(Qt::AlignCenter);
        QLabel *sub = new QLabel(
            QStringLiteral("全国铁路客运实训平台 · 购票与运营管理一体化"),
            this);
        sub->setObjectName(QStringLiteral("modeSub"));
        sub->setAlignment(Qt::AlignCenter);
        layout->addWidget(title);
        layout->addWidget(sub);
        layout->addSpacing(24);

        QHBoxLayout *cards = new QHBoxLayout();
        cards->setSpacing(22);
        ModeCard *ticketCard = new ModeCard(
            QStringLiteral("乘客购票"),
            QStringLiteral("选择出发地与目的地，浏览每日车次，自由选择车厢与座位，"
                           "填写乘客信息并出票。"),
            QStringLiteral("进入购票系统  →"), QStringLiteral("modeTicket"),
            this);
        ModeCard *adminCard = new ModeCard(
            QStringLiteral("运营管理"),
            QStringLiteral("管理每日车次、列车与路线，查看站点与编组，"
                           "通过座席图查看乘客与座席占用情况。"),
            QStringLiteral("进入管理员系统  →"), QStringLiteral("modeAdmin"),
            this);
        cards->addWidget(ticketCard);
        cards->addWidget(adminCard);
        layout->addLayout(cards);
        layout->addStretch();
        QLabel *foot = new QLabel(
            QStringLiteral("支持中文输入（Ctrl+Space 切换中英文） · 关闭子窗口可返回本页"),
            this);
        foot->setObjectName(QStringLiteral("modeFoot"));
        foot->setAlignment(Qt::AlignCenter);
        layout->addWidget(foot);

        connect(ticketCard->button, &QPushButton::clicked, this,
                [this]() { choice = 0; accept(); });
        connect(adminCard->button, &QPushButton::clicked, this,
                [this]() { choice = 1; accept(); });
    }

    int choice = -1;
};

} // namespace

static void ensureChineseInput()
{
#ifdef Q_OS_LINUX
    if (qEnvironmentVariableIsEmpty("QT_IM_MODULE")) {
        qputenv("QT_IM_MODULE", "fcitx");
    }
    if (qEnvironmentVariableIsEmpty("XMODIFIERS")) {
        qputenv("XMODIFIERS", "@im=fcitx");
    }
    if (qEnvironmentVariableIsEmpty("GTK_IM_MODULE")) {
        qputenv("GTK_IM_MODULE", "fcitx");
    }
    if (qEnvironmentVariableIsEmpty("SDL_IM_MODULE")) {
        qputenv("SDL_IM_MODULE", "fcitx");
    }
    /* WSLg 的 Wayland 合成器拒绝 input-method 绑定，强制 Qt 走 X11(XWayland) */
    if (!qEnvironmentVariableIsEmpty("DISPLAY") &&
        qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "xcb");
    }
    bool running = QProcess::execute(
                       QStringLiteral("pgrep"),
                       {QStringLiteral("-x"), QStringLiteral("fcitx5")}) == 0;
    if (!running) {
        QProcess::startDetached(
            QStringLiteral("sh"),
            {QStringLiteral("-c"),
             QStringLiteral("if command -v fcitx5 >/dev/null 2>&1; then "
                            "env -u WAYLAND_DISPLAY nohup fcitx5 -d "
                            "--disable=wayland,waylandim >/dev/null 2>&1 & "
                            "fi")});
        QThread::msleep(500);
    }
#endif
}

int main(int argc, char **argv)
{
    ensureChineseInput();
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("railsys"));
    app.setOrganizationName(QStringLiteral("railsys"));
    applyRailsysTheme(app);

    const QString smoke = qEnvironmentVariable("RAILSYS_QT_SMOKE");
    if (!smoke.isEmpty()) {
        bool is_ticket = smoke == QStringLiteral("ticket") ||
                         smoke == QStringLiteral("ticket-date");
        QWidget *window = is_ticket
                              ? static_cast<QWidget *>(new TicketWindow())
                              : static_cast<QWidget *>(new AdminWindow());
        if (smoke == QStringLiteral("ticket-date")) {
            QDateEdit *dateEdit = window->findChild<QDateEdit *>();
            if (dateEdit != nullptr) {
                dateEdit->setDate(dateEdit->date().addDays(1));
            }
        }
        if (smoke == QStringLiteral("diagram")) {
            QTabWidget *tabs = window->findChild<QTabWidget *>();
            if (tabs != nullptr) {
                tabs->setCurrentIndex(3);
            }
        }
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
        const QString shot = qEnvironmentVariable("RAILSYS_QT_SHOT");
        QTimer::singleShot(500, [window, shot]() {
            if (!shot.isEmpty()) {
                window->grab().save(shot);
            }
            QCoreApplication::quit();
        });
        int rc = app.exec();
        if (window != nullptr && !window->testAttribute(Qt::WA_DeleteOnClose)) {
            delete window;
        }
        return rc;
    }

    for (;;) {
        ModeDialog dialog;
        if (dialog.exec() != QDialog::Accepted || dialog.choice < 0) {
            break;
        }
        QEventLoop loop;
        QWidget *window;
        if (dialog.choice == 0) {
            window = new TicketWindow();
        } else {
            window = new AdminWindow();
        }
        window->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(window, &QObject::destroyed, &loop,
                         &QEventLoop::quit);
        window->show();
        loop.exec();
    }
    return 0;
}
