// 20261119 ZJH 工业风深色样式
#include "Theme.h"

#include <QApplication>

#include <utility>

#include "Brand.h"

namespace gw {

namespace {

// 20261128 ZJH 配色、圆角集中在这一张表里（贴牌、调色只改这里）：样式表里写 @名字，套用前换成值。
// 长的名字放前面，免得 @ngBg 先被 @ng 换掉一半
const std::pair<const char*, const char*> s_arrTokens[] = {
    {"@accentBg", "rgba(47, 111, 214, 0.28)"},  // 20261128 ZJH 选中行的淡蓝底
    {"@accentHi", "#4a86e8"},                   // 20261128 ZJH 强调色悬停
    {"@accent", "#2f6fd6"},                     // 20261128 ZJH 强调色：选中、当前、输入框焦点
    {"@okBg", "rgba(64, 214, 140, 0.14)"},      // 20261128 ZJH 合格、做完：淡绿底
    {"@okLine", "rgba(64, 214, 140, 0.45)"},    // 20261128 ZJH 合格、做完：绿边
    {"@ok", "#40d68c"},                         // 20261128 ZJH 合格、做完：绿字
    {"@ngBg", "rgba(255, 92, 92, 0.16)"},       // 20261128 ZJH 不合格、有问题：淡红底
    {"@ngLine", "rgba(255, 92, 92, 0.50)"},     // 20261128 ZJH 不合格、有问题：红边
    {"@ngSolid", "#b8393d"},                    // 20261128 ZJH 停止、报警、删除悬停：实心红底
    {"@ng", "#ff5c5c"},                         // 20261128 ZJH 不合格、有问题：红字
    {"@goSolid", "#1f8a52"},                    // 20261128 ZJH 启动：实心绿底
    {"@warn", "#ffb347"},                       // 20261128 ZJH 提醒：橙字
    {"@bgDeep", "#10141a"},                     // 20261128 ZJH 输入框、列表的底（比面板深一档）
    {"@bgBar", "#11151b"},                      // 20261128 ZJH 顶栏、读数条的底
    {"@bgPanel", "#161b22"},                    // 20261128 ZJH 左栏、右栏、工具库、流程条的底
    {"@bgRaised", "#232a33"},                   // 20261128 ZJH 表头、页签、悬停行（比面板亮一档）
    {"@bg", "#1b2028"},                         // 20261128 ZJH 整个窗口的底
    {"@btnHover", "#36404f"},                   // 20261128 ZJH 按钮悬停
    {"@btn", "#2b333f"},                        // 20261128 ZJH 按钮底
    {"@line2", "#3a4555"},                      // 20261128 ZJH 按钮边、滚动条
    {"@line", "#2b333f"},                       // 20261128 ZJH 分隔线、输入框边
    {"@text", "#dfe6ef"},                       // 20261128 ZJH 正文
    {"@sub", "#aab6c6"},                        // 20261128 ZJH 次一级的字：小标题、参数名
    {"@muted", "#8d9aad"},                      // 20261128 ZJH 说明、提示
    {"@dim", "#5d6878"},                        // 20261128 ZJH 不能用的字、流程条的箭头
    {"@radius", "4px"},                         // 20261128 ZJH 按钮、输入框、卡片的圆角
};

// 20261119 ZJH 深色背景、高对比文字；步骤条按 state 属性上色
// 20261125 ZJH 表头、页签、滚动条、悬停说明也给深色：不给的话 Windows 自带样式画浅底，配上全局浅色字就看不清
// 20261127 ZJH 顶栏左上角只留图标，不写字（用户 2026-11-27 定）：这个按钮透明底、不带框，图标四周留一点白
// （顶栏在 1024 宽下不能超）；鼠标移上去给一个淡底，看得出能点
// 20261128 ZJH 调机画面观感（用户 2026-11-28 说不美观）：流程条一步一个小胶囊，顶栏的红字改成红底小标签，
// 左栏小标题分区、工具列表行高加大、选中行左边一条蓝线，右栏状态三行一块浅底，读数条做成状态栏。
// 顶栏按钮左右留白从 10 收到 8：给小标签腾地方，1024 宽照样排得下（tst_ui_mainline、tst_ui_brand 卡这个）
const char* const s_pStyle = R"qss(
QWidget { background: @bg; color: @text; font-size: 13px; }
QPushButton { background: @btn; border: 1px solid @line2; padding: 4px 10px; border-radius: @radius; }
QPushButton:hover { background: @btnHover; }
QPushButton:pressed { background: @bgRaised; }
QPushButton:disabled { color: @dim; background: @bgRaised; border-color: @line; }
QLabel:disabled, QCheckBox:disabled { color: @dim; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: @dim; background: #1b2027; }
QPushButton:checked { background: @accent; border-color: @accent; color: #ffffff; }
QPushButton:checked:hover { background: @accentHi; }

#topBar { background: @bgBar; border-bottom: 1px solid @line; }
#topBar QLabel { background: transparent; }
#topBar QPushButton { padding: 4px 8px; }
#topBar #appName { background: transparent; border: none; padding: 2px 6px; }
#topBar #appName:hover { background: @btn; border-radius: @radius; }
#topBar #btnModeRun { border-top-right-radius: 0; border-bottom-right-radius: 0; }
#topBar #btnModeSetup { border-top-left-radius: 0; border-bottom-left-radius: 0; border-left: none; }
#topBar #btnStart { background: @goSolid; border-color: @goSolid; color: #ffffff; }
#topBar #btnStart:hover { background: #26a362; }
#topBar #btnStop, #topBar #btnAlarm { background: @ngSolid; border-color: @ngSolid; color: #ffffff; }
#topBar #btnExit:hover { background: @ngSolid; border-color: @ngSolid; }
#topBar #userLabel { color: @muted; }
#topBar #userLabel[state="ng"], #topBar #halconWarn { color: #ffd0d0; background: @ngBg; border: 1px solid @ngLine;
    border-radius: 3px; padding: 1px 5px; font-weight: bold; }

#stepBar { background: @bgPanel; border-bottom: 1px solid @line; }
#stepBar QLabel { background: transparent; }
#stepBar QPushButton { background: transparent; border: 1px solid @line; border-radius: 11px; padding: 2px 10px; }
#stepBar QPushButton:hover { background: @btn; }
#stepBar QPushButton[state="done"] { color: @ok; background: @okBg; border-color: @okLine; }
#stepBar QPushButton[state="bad"] { color: @ng; background: @ngBg; border-color: @ngLine; font-weight: bold; }
#stepBar QPushButton[state="todo"] { color: @muted; }
#stepBar QLabel[role="sep"] { color: @dim; font-size: 15px; padding: 0 1px; }
#stepBar #stepHint { color: @sub; padding-left: 10px; }
#stepBar #frameVerdict { color: @muted; padding: 1px 8px; border: 1px solid @line; border-radius: 3px; }
#stepBar #frameVerdict[state="ok"] { color: @ok; background: @okBg; border-color: @okLine; font-weight: bold; }
#stepBar #frameVerdict[state="ng"] { color: @ng; background: @ngBg; border-color: @ngLine; font-weight: bold; }

#leftPanel, #rightPanel { background: @bgPanel; }
QLabel[role="section"] { color: @sub; font-weight: bold; padding: 4px 0 1px 0; }
#toolList::item { padding: 4px 4px; border-left: 3px solid transparent; }
#toolList::item:hover { background: @bgRaised; }
#toolList::item:selected { background: @accentBg; border-left: 3px solid @accent; }
#shotTree::item { padding: 1px 0; }
#shotTree::item:hover { background: @bgRaised; }
#shotTree::item:selected { background: @accentBg; color: #ffffff; }

#rightPanel #toolName { font-size: 14px; font-weight: bold; }
#rightPanel #btnDelete:hover { background: @ngSolid; border-color: @ngSolid; }
#rightPanel #toolInfo { background: @bgBar; border: 1px solid @line; border-radius: @radius; }
#rightPanel #toolInfo QLabel { background: transparent; }
#rightPanel #toolStatus[state="ok"] { color: @ok; }
#rightPanel #toolStatus[state="bad"] { color: @ng; }
#rightPanel #followLabel, #rightPanel #toolScope, #rightPanel #shotScope { color: @muted; }
#rightPanel #rowLabel { color: @sub; }

#centerStack #pinInfo { font-weight: bold; padding-right: 6px; }
#centerStack #pinWhere { color: @muted; }
#centerStack #readout { background: @bgBar; color: @sub; border: 1px solid @line; border-radius: @radius;
    padding: 3px 8px; }

#toolLibrary { border-left: 1px solid @line; border-right: 1px solid @line; }
#toolLibrary, #toolLibrary QWidget { background: @bgPanel; }
#toolLibrary #libTitle { font-weight: bold; font-size: 14px; color: #ffffff; }
#toolLibrary #libHint, #toolLibrary #libFoldedLabel { color: @muted; font-size: 12px; }
#toolLibrary #libDesc { color: @sub; font-size: 12px; background: @bgDeep; border: 1px solid @line;
    border-radius: @radius; padding: 6px; }
#toolLibrary QPushButton[role="fold"] { padding: 0; background: @bgRaised; }
#toolLibrary QPushButton[role="fold"]:hover { background: @btnHover; }
#toolLibrary QPushButton[role="cat"] { background: transparent; border: none; border-bottom: 1px solid @line;
    border-radius: 0; text-align: left; padding: 6px 2px 3px 2px; color: @sub; font-weight: bold; }
#toolLibrary QPushButton[role="cat"]:hover { color: #ffffff; }
#toolLibrary QPushButton[role="tool"] { background: transparent; border: 1px solid transparent; text-align: left;
    padding: 3px 8px; font-size: 14px; }
#toolLibrary QPushButton[role="tool"]:hover { background: @btn; border-color: @line2; }
#toolLibrary QPushButton[role="tool"]:pressed { background: @accent; border-color: @accent; }
#toolLibrary QPushButton[role="tool"]:disabled { color: @dim; }

QListWidget, QTreeWidget, QTableWidget, QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: @bgDeep; border: 1px solid @line; border-radius: 3px; }
QLineEdit, QSpinBox, QDoubleSpinBox { padding: 1px 2px; selection-background-color: @accent; }
QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover, QComboBox:hover { border-color: @line2; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color: @accent; }
QComboBox QAbstractItemView { background: @bgDeep; border: 1px solid @line2; selection-background-color: @accent;
    selection-color: #ffffff; outline: none; }
QListWidget, QTreeWidget, QTableWidget { outline: none; }
QHeaderView { background: @bgPanel; }
QHeaderView::section { background: @bgRaised; color: #c4cfdc; border: none; border-right: 1px solid @line;
    border-bottom: 1px solid @line; padding: 3px 4px; }
QTableCornerButton::section { background: @bgRaised; border: none; border-right: 1px solid @line;
    border-bottom: 1px solid @line; }
QTableView { gridline-color: @line; selection-background-color: @accentBg; }
QTabWidget::pane { border: 1px solid @line; top: -1px; }
QTabBar::tab { background: @bgRaised; color: @sub; border: 1px solid @line; border-top: 2px solid transparent;
    padding: 3px 10px 4px 10px; }
QTabBar::tab:selected { background: @bgDeep; color: #ffffff; border-bottom-color: @bgDeep; border-top-color: @accent; }
QTabBar::tab:hover:!selected { background: @btn; }
QScrollBar:horizontal { background: @bgPanel; height: 12px; margin: 0; }
QScrollBar:vertical { background: @bgPanel; width: 12px; margin: 0; }
QScrollBar::handle { background: @line2; border-radius: 4px; }
QScrollBar::handle:horizontal { min-width: 24px; margin: 2px 0; }
QScrollBar::handle:vertical { min-height: 24px; margin: 0 2px; }
QScrollBar::handle:hover { background: #4b586b; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QToolTip { background: @btn; color: #ffffff; border: 1px solid #4b586b; padding: 4px; }
#lineVerdict { font-size: 48px; font-weight: bold; }
#lineVerdict[state="ok"] { color: @ok; }
#lineVerdict[state="ng"] { color: @ng; }
#lineVerdict[state="idle"] { color: @muted; }
#topBar #lineBadge { font-weight: bold; border-radius: 3px; padding: 1px 8px; color: @muted; border: 1px solid @line2; }
#topBar #lineBadge[state="ok"] { color: @ok; background: @okBg; border-color: @okLine; }
#topBar #lineBadge[state="ng"] { color: #ffd0d0; background: @ngBg; border-color: @ngLine; }
#measureHead { background: @bgPanel; border: 1px solid @line; border-radius: @radius; }
#measureHead QLabel { background: transparent; }
#measureTitle { color: @sub; font-weight: bold; }
#measureHead QPushButton { padding: 1px 10px; }
#measureHead QPushButton[seg="first"] { border-top-right-radius: 0; border-bottom-right-radius: 0; }
#measureHead QPushButton[seg="mid"] { border-radius: 0; border-left: none; }
#measureHead QPushButton[seg="last"] { border-top-left-radius: 0; border-bottom-left-radius: 0; border-left: none; }
#btnMeasureFold { background: transparent; border-color: transparent; color: @muted; }
#btnMeasureFold:hover { color: @text; background: @btn; }
#btnSideToggle { background: @bgPanel; border: 1px solid @line; border-radius: @radius; padding: 0; color: @muted;
    font-size: 15px; }
#btnSideToggle:hover { background: @btn; color: @text; }
QWidget[tileCell="true"] { background: @bgPanel; border: 1px solid @line2; border-radius: @radius; }
QLabel[tileHead="bar"] { background: @bgRaised; color: @sub; padding: 3px 8px; border: none;
    border-bottom: 1px solid @line; border-top-left-radius: 3px; border-top-right-radius: 3px; }
QLabel[tileHead="group"] { background: @bgPanel; color: @sub; padding: 3px 8px; border: 1px solid @line2;
    border-radius: @radius; }
QWidget[stationGroup="true"] { background: @bgDeep; border: 1px solid @line; border-radius: @radius; }
QLabel[tileHead="station"] { background: transparent; color: @text; font-weight: bold; padding: 1px 2px; border: none; }
QLabel[stationVerdict="true"] { font-size: 18px; font-weight: bold; padding: 0 6px; color: @muted;
    background: transparent; border: none; }
QLabel[stationVerdict="true"][state="ok"] { color: @ok; }
QLabel[stationVerdict="true"][state="ng"] { color: @ng; }
#btnSideHide { padding: 1px 8px; }
#shotDetailHead { color: @text; font-weight: bold; padding: 2px 0 4px 0; }
#shotDetailRecord { color: @sub; background: @bgPanel; border: 1px solid @line; border-radius: @radius; padding: 6px; }
#toast { background: @accent; color: white; padding: 6px; border-radius: @radius; }
#busyBox { background: #1c2430; border: 1px solid @accent; border-radius: 6px; }
#busyText { color: white; font-size: 15px; }
#busyElapsed { color: @muted; }
#busyBar { background: @bgDeep; border: 1px solid @line; border-radius: 3px; min-height: 12px; max-height: 12px; }
#busyBar::chunk { background: @accent; border-radius: 2px; }
)qss";

}  // namespace

// 20261128 ZJH 把样式表里的 @名字换成配色表里的值
QString themeStyleSheet() {
    QString strStyle = QString::fromUtf8(s_pStyle);
    for (const auto& [pName, pValue] : s_arrTokens) {
        strStyle.replace(QLatin1String(pName), QLatin1String(pValue));
    }
    return strStyle;
}

void applyTheme(QApplication& app) {
    // 20261127 ZJH 窗口图标也在这里定：主窗口、各个小框、任务栏上都是它
    QApplication::setWindowIcon(brandIcon());
    app.setStyleSheet(themeStyleSheet());
}

}  // namespace gw
