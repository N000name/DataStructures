#ifndef RAILSYS_QT_THEME_H
#define RAILSYS_QT_THEME_H

#include <QApplication>
#include <QColor>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStringList>

static inline QIcon makeRailsysIcon()
{
    QPixmap pix(64, 64);
    pix.fill(Qt::transparent);
    QPainter painter(&pix);

    painter.setRenderHint(QPainter::Antialiasing, true);
    QLinearGradient grad(0, 0, 64, 64);
    grad.setColorAt(0.0, QColor("#0b3d91"));
    grad.setColorAt(1.0, QColor("#1e88e5"));
    QPainterPath path;
    path.addRoundedRect(QRectF(2, 2, 60, 60), 15, 15);
    painter.fillPath(path, grad);
    QFont font(QStringLiteral("Noto Sans CJK SC"), 34);
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(QRect(0, 0, 64, 64), Qt::AlignCenter,
                     QStringLiteral("R"));
    painter.setPen(QPen(QColor(255, 255, 255, 210), 2.5));
    painter.drawLine(14, 49, 50, 49);
    painter.end();
    return QIcon(pix);
}

static inline void applyRailsysTheme(QApplication &app)
{
    QStringList families = QFontDatabase().families();
    QStringList preferred = {
        QStringLiteral("Noto Sans CJK SC"),
        QStringLiteral("Noto Sans CJK"),
        QStringLiteral("WenQuanYi Micro Hei"),
        QStringLiteral("WenQuanYi Zen Hei"),
        QStringLiteral("Source Han Sans SC"),
        QStringLiteral("Microsoft YaHei")
    };
    for (const QString &family : preferred) {
        if (families.contains(family)) {
            QFont font(family, 10);
            font.setStyleStrategy(QFont::PreferAntialias);
            app.setFont(font);
            break;
        }
    }
    app.setWindowIcon(makeRailsysIcon());
    app.setStyleSheet(R"QSS(
        * { outline: none; }
        QWidget { background: #f2f5f9; color: #1e293b;
                  font-size: 14px; }
        QMainWindow { background: #eef2f8; }
        QDialog { background: #f5f7fb; }
        QLabel { background: transparent; }
        QToolTip { background: #102a43; color: #f8fafc;
                   border: none; padding: 5px 8px; border-radius: 4px; }

        QLabel#heroTitle { color: white; font-size: 20px; font-weight: 700; }
        QLabel#heroSub { color: #dbeafe; font-size: 12px; }
        QLabel#sectionTitle { color: #0f3d7a; font-size: 16px;
                              font-weight: 700; }
        QLabel#cardTitle { color: #0f3d7a; font-size: 15px;
                           font-weight: 700; }
        QLabel#muted { color: #64748b; }
        QLabel#errorText { color: #dc2626; font-weight: 600; }
        QLabel#successText { color: #15803d; font-weight: 600; }
        QLabel#summaryChip { background: #ffffff; color: #0f3d7a;
                             border: 1px solid #dbe5f3;
                             border-radius: 12px; padding: 4px 12px;
                             font-size: 12px; }
        QLabel#heroChip { background: rgba(255,255,255,0.16);
                          color: white; border-radius: 11px;
                          padding: 3px 11px; font-size: 12px; }
        QLabel#previewBox { background: #f1f5fb; border: 1px solid #dbe5f3;
                            border-radius: 8px; padding: 9px 11px;
                            color: #334155; }
        QLabel#routeBox { background: #eef5ff; border: 1px solid #d6e6fb;
                          border-radius: 8px; padding: 8px 11px;
                          color: #1e3a5f; }
        QLabel#stepPill { border-radius: 12px; padding: 4px 12px;
                          color: #94a3b8; font-size: 12px;
                          background: transparent; }
        QLabel#stepPill[stepState="active"] { background: #1565c0;
                                               color: white;
                                               font-weight: 700; }
        QLabel#stepPill[stepState="done"] { background: #dbeafe;
                                             color: #1d4ed8; }
        QLabel#stepSep { color: #cbd5e1; font-size: 13px; }
        QLabel#seatSummaryBar { background: #eef5ff;
                                border: 1px solid #d6e6fb;
                                border-radius: 8px; padding: 9px 11px;
                                color: #0b3d91; font-weight: 600; }
        QLabel#successCard { background: #f0fdf4;
                             border: 2px solid #4ade80;
                             border-radius: 14px;
                             padding: 30px 40px; color: #14532d;
                             font-size: 15px; }

        QWidget#hero { background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                         stop:0 #0b3d91, stop:0.55 #1565c0,
                         stop:1 #1e88e5);
                       border-radius: 12px; }
        QWidget#hero QLabel { color: white; }
        QWidget#hero QPushButton { background: rgba(255,255,255,0.14);
                                   color: white;
                                   border: 1px solid rgba(255,255,255,0.30);
                                   padding: 6px 14px; border-radius: 7px;
                                   font-weight: 600; }
        QWidget#hero QPushButton:hover { background: rgba(255,255,255,0.26); }
        QWidget#hero QDateEdit { background: rgba(255,255,255,0.95);
                                 color: #0f3d7a; font-weight: 700;
                                 border-radius: 7px; padding: 5px 9px;
                                 border: none; min-width: 112px; }

        QPushButton { background: #ffffff; color: #1e293b;
                      border: 1px solid #d3dce8; border-radius: 7px;
                      padding: 6px 14px; font-weight: 500; }
        QPushButton:hover { background: #eef5ff; border-color: #8ab4e8;
                            color: #0f3d7a; }
        QPushButton:pressed { background: #dbeafe; }
        QPushButton:disabled { background: #f1f5f9; color: #94a3b8;
                               border-color: #e2e8f0; }
        QPushButton#primary { background: qlineargradient(x1:0, y1:0,
                                 x2:0, y2:1, stop:0 #1e88e5,
                                 stop:1 #1565c0); color: white;
                              border: none; font-weight: 700;
                              padding: 8px 20px; }
        QPushButton#primary:hover { background: #1976d2; }
        QPushButton#primary:disabled { background: #a9c9ee; }
        QPushButton#success { background: qlineargradient(x1:0, y1:0,
                                 x2:0, y2:1, stop:0 #22a06b,
                                 stop:1 #15803d); color: white;
                              border: none; font-weight: 700;
                              padding: 8px 20px; }
        QPushButton#success:hover { background: #16a34a; }
        QPushButton#success:disabled { background: #a7d7b9; }
        QPushButton#danger { background: #fff5f5; color: #b91c1c;
                             border: 1px solid #fca5a5; font-weight: 600; }
        QPushButton#danger:hover { background: #fee2e2;
                                   border-color: #f87171; }
        QPushButton#warn { background: #fff7ed; color: #c2410c;
                           border: 1px solid #fdba74; font-weight: 600; }
        QPushButton#warn:hover { background: #ffedd5; }
        QPushButton#link { background: transparent; border: none;
                           color: #1565c0; padding: 4px 8px;
                           font-weight: 600; }
        QPushButton#link:hover { color: #0d47a1;
                                 text-decoration: underline; }

        QLineEdit, QComboBox, QSpinBox, QDateEdit, QTimeEdit {
            background: white; border: 1px solid #d3dce8;
            border-radius: 7px; padding: 6px 9px;
            selection-background-color: #bfdbfe;
            selection-color: #0f172a; min-height: 18px; }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus,
        QDateEdit:focus, QTimeEdit:focus { border: 1px solid #3b82f6;
                                           background: #ffffff; }
        QLineEdit:disabled, QComboBox:disabled { background: #f1f5f9;
                                                 color: #94a3b8; }
        QComboBox::drop-down, QDateEdit::drop-down {
            border: none; width: 22px; }
        QComboBox QAbstractItemView { background: white;
            border: 1px solid #d3dce8; selection-background-color: #dbeafe;
            selection-color: #0f2a52; outline: none; }

        QTabWidget::pane { border: 1px solid #dde4ee; border-radius: 10px;
                           background: white; top: -1px; }
        QTabBar::tab { padding: 9px 24px; margin-right: 4px;
                       background: transparent; color: #64748b;
                       border: none; border-bottom: 2px solid transparent;
                       font-weight: 500; }
        QTabBar::tab:hover { color: #1565c0; }
        QTabBar::tab:selected { color: #1565c0; font-weight: 700;
                                border-bottom: 2px solid #1565c0; }
        QTabWidget > QWidget { background: white; }

        QTableWidget, QTableView { background: white;
            alternate-background-color: #f8fafd;
            border: 1px solid #dde4ee; border-radius: 9px;
            gridline-color: #eef2f7;
            selection-background-color: #dbeafe;
            selection-color: #0f172a; }
        QTableWidget::item { padding: 5px 6px; }
        QHeaderView::section { background: #eef3fa; color: #475569;
            padding: 7px 8px; border: none;
            border-bottom: 1px solid #dde4ee; font-weight: 700;
            font-size: 12px; }
        QTableCornerButton::section { background: #eef3fa; border: none; }

        QListWidget { background: white; border: 1px solid #dde4ee;
                      border-radius: 9px; outline: none;
                      padding: 3px; }
        QListWidget::item { padding: 8px 9px; border-radius: 6px;
                            margin: 1px 2px; border: none; }
        QListWidget::item:hover { background: #f1f7ff; }
        QListWidget::item:selected { background: #dbeafe; color: #0d47a1;
                                     font-weight: 600; }

        QGroupBox { border: 1px solid #e1e8f2; border-radius: 10px;
                    margin-top: 14px; background: white;
                    font-weight: 700; color: #0f3d7a; }
        QGroupBox::title { subcontrol-origin: margin; left: 12px;
                           padding: 0 6px; }
        QGroupBox > QWidget { background: transparent; }

        QScrollArea { border: none; background: transparent; }
        QScrollArea > QWidget > QWidget { background: transparent; }
        QScrollBar:vertical { background: transparent; width: 9px;
                              margin: 2px; }
        QScrollBar::handle:vertical { background: #c7d2e2;
                                      border-radius: 4px; min-height: 28px; }
        QScrollBar::handle:vertical:hover { background: #9fb3cc; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0; }
        QScrollBar:horizontal { background: transparent; height: 9px;
                                margin: 2px; }
        QScrollBar::handle:horizontal { background: #c7d2e2;
                                        border-radius: 4px; min-width: 28px; }
        QScrollBar::handle:horizontal:hover { background: #9fb3cc; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
            width: 0; }

        QCheckBox, QRadioButton { spacing: 7px; background: transparent; }
        QRadioButton#typeRadio { font-size: 15px; padding: 10px 13px;
                                 background: white;
                                 border: 1px solid #d9e2ee;
                                 border-radius: 8px; margin: 4px 0; }
        QRadioButton#typeRadio:hover { border-color: #8ab4e8;
                                       background: #f5f9ff; }
        QRadioButton#typeRadio:checked { border: 2px solid #1565c0;
                                         background: #eef5ff;
                                         color: #0d47a1; font-weight: 700; }

        QStatusBar { background: #eef3fa; color: #334155;
                     border-top: 1px solid #dde4ee; }
        QStatusBar::item { border: none; }

        QPushButton#modeDirect, QPushButton#modeTransfer {
            background: #ffffff; color: #334155;
            border: 2px solid #d3dce8; border-radius: 11px;
            padding: 13px 22px; font-size: 16px; font-weight: 700;
            min-height: 26px; }
        QPushButton#modeDirect:hover, QPushButton#modeTransfer:hover {
            border-color: #8ab4e8; background: #f5f9ff; color: #0f3d7a; }
        QPushButton#modeDirect:checked {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                        stop:0 #1e88e5, stop:1 #1565c0);
            color: white; border: 2px solid #0f3d7a; }
        QPushButton#modeTransfer:checked {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                        stop:0 #0d9488, stop:1 #0f766e);
            color: white; border: 2px solid #115e59; }
        QPushButton#modeDirect:disabled, QPushButton#modeTransfer:disabled {
            background: #f1f5f9; color: #94a3b8;
            border: 2px dashed #dbe3ee; }
        QLabel#modeHint { background: #f8fafd; border: 1px solid #e2e8f0;
                          border-radius: 8px; padding: 8px 11px;
                          color: #475569; font-size: 13px; }

        QDialog#modeDialog { background: qlineargradient(x1:0, y1:0,
                               x2:1, y2:1, stop:0 #071e46,
                               stop:0.45 #0b3d91, stop:1 #1976d2); }
        QLabel#modeTitle { color: white; font-size: 32px;
                           font-weight: 800; }
        QLabel#modeSub { color: #cfe4ff; font-size: 14px; }
        QLabel#modeFoot { color: #a9c8ee; font-size: 12px; }
        QFrame#modeCard { background: rgba(255,255,255,0.10);
                          border: 1px solid rgba(255,255,255,0.22);
                          border-radius: 14px; }
        QLabel#modeCardTitle { color: white; font-size: 19px;
                               font-weight: 700; }
        QLabel#modeCardDesc { color: #d7e9ff; font-size: 12px; }
        QPushButton#modeTicket, QPushButton#modeAdmin {
            background: white; color: #0b3d91; border: none;
            border-radius: 9px; padding: 9px 18px;
            font-size: 15px; font-weight: 700; }
        QPushButton#modeTicket:hover, QPushButton#modeAdmin:hover {
            background: #e3f2fd; color: #071e46; }
    )QSS");
}

#endif
