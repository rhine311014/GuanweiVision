// 20261119 ZJH 工业风深色样式
#include "Theme.h"

#include <QApplication>

#include "Brand.h"

namespace gw {

// 20261119 ZJH 深色背景、高对比文字；步骤条按 state 属性上色
// 20261125 ZJH 表头、页签、滚动条、悬停说明也给深色：不给的话 Windows 自带样式画浅底，配上全局浅色字就看不清
// 20261127 ZJH 顶栏「观微」前面加了图标：这个按钮自己的底色、边框、左右留白去掉，正好把图标占的宽度让出来
// （顶栏在 1024 宽下不能超）；鼠标移上去字变蓝，看得出能点
void applyTheme(QApplication& app) {
    // 20261127 ZJH 窗口图标也在这里定：主窗口、各个小框、任务栏上都是它
    QApplication::setWindowIcon(brandIcon());
    app.setStyleSheet(QStringLiteral(R"qss(
QWidget { background: #1b2028; color: #dfe6ef; font-size: 13px; }
#topBar { background: #11151b; border-bottom: 1px solid #2b333f; }
QPushButton { background: #2b333f; border: 1px solid #3a4555; padding: 4px 10px; border-radius: 3px; }
#appName { font-weight: bold; font-size: 16px; color: #ffffff; background: transparent; border: none; padding: 4px 0; }
#appName:hover { color: #63a2ff; background: transparent; }
QPushButton:hover { background: #36404f; }
QPushButton:disabled { color: #5d6878; background: #232a33; }
QLabel:disabled, QCheckBox:disabled { color: #5d6878; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: #5d6878; background: #1b2027; }
QPushButton:checked { background: #2f6fd6; border-color: #2f6fd6; }
#btnStart { background: #1f8a52; }
#btnStop, #btnAlarm { background: #b8393d; }
#stepBar { background: #161b22; border-bottom: 1px solid #2b333f; }
#stepBar QPushButton[state="done"] { color: #40d68c; }
#stepBar QPushButton[state="bad"] { color: #ff5c5c; }
#stepBar QPushButton[state="todo"] { color: #8d9aad; }
#leftPanel, #rightPanel { background: #161b22; }
#toolLibrary { border-left: 1px solid #2b333f; border-right: 1px solid #2b333f; }
#toolLibrary, #toolLibrary QWidget { background: #161b22; }
#toolLibrary #libTitle { font-weight: bold; font-size: 14px; color: #ffffff; }
#toolLibrary #libHint, #toolLibrary #libFoldedLabel { color: #8d9aad; font-size: 12px; }
#toolLibrary #libDesc { color: #aab6c6; font-size: 12px; background: #10141a; border: 1px solid #2b333f;
    border-radius: 3px; padding: 6px; }
#toolLibrary QPushButton[role="fold"] { padding: 0; background: #232a33; }
#toolLibrary QPushButton[role="fold"]:hover { background: #36404f; }
#toolLibrary QPushButton[role="cat"] { background: transparent; border: none; border-bottom: 1px solid #2b333f;
    border-radius: 0; text-align: left; padding: 4px 2px 3px 2px; color: #aab6c6; font-weight: bold; }
#toolLibrary QPushButton[role="cat"]:hover { color: #ffffff; }
#toolLibrary QPushButton[role="tool"] { background: transparent; border: 1px solid transparent; text-align: left;
    padding: 3px 8px; font-size: 14px; }
#toolLibrary QPushButton[role="tool"]:hover { background: #2b333f; border-color: #3a4555; }
#toolLibrary QPushButton[role="tool"]:pressed { background: #2f6fd6; border-color: #2f6fd6; }
#toolLibrary QPushButton[role="tool"]:disabled { color: #5d6878; }
QListWidget, QTreeWidget, QTableWidget, QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: #10141a; border: 1px solid #2b333f; }
QHeaderView { background: #161b22; }
QHeaderView::section { background: #232a33; color: #c4cfdc; border: none; border-right: 1px solid #2b333f;
    border-bottom: 1px solid #2b333f; padding: 3px 4px; }
QTableCornerButton::section { background: #232a33; border: none; border-right: 1px solid #2b333f;
    border-bottom: 1px solid #2b333f; }
QTableView { gridline-color: #2b333f; }
QTabWidget::pane { border: 1px solid #2b333f; top: -1px; }
QTabBar::tab { background: #232a33; color: #aab6c6; border: 1px solid #2b333f; padding: 4px 10px; }
QTabBar::tab:selected { background: #10141a; color: #ffffff; border-bottom-color: #10141a; }
QTabBar::tab:hover:!selected { background: #2b333f; }
QScrollBar:horizontal { background: #161b22; height: 12px; margin: 0; }
QScrollBar:vertical { background: #161b22; width: 12px; margin: 0; }
QScrollBar::handle { background: #3a4555; border-radius: 4px; }
QScrollBar::handle:horizontal { min-width: 24px; margin: 2px 0; }
QScrollBar::handle:vertical { min-height: 24px; margin: 0 2px; }
QScrollBar::handle:hover { background: #4b586b; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QToolTip { background: #2b333f; color: #ffffff; border: 1px solid #4b586b; padding: 4px; }
#lineVerdict { font-size: 48px; font-weight: bold; }
#lineVerdict[state="ok"] { color: #40d68c; }
#lineVerdict[state="ng"] { color: #ff5c5c; }
#lineVerdict[state="idle"] { color: #8d9aad; }
#toast { background: #2f6fd6; color: white; padding: 6px; border-radius: 4px; }
#busyBox { background: #1c2430; border: 1px solid #2f6fd6; border-radius: 6px; }
#busyText { color: white; font-size: 15px; }
#busyElapsed { color: #8d9aad; }
#busyBar { background: #10141a; border: 1px solid #2b333f; border-radius: 3px; min-height: 12px; max-height: 12px; }
#busyBar::chunk { background: #2f6fd6; border-radius: 2px; }
)qss"));
}

}  // namespace gw
