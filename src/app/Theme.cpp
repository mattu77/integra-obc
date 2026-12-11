#include "Theme.h"

#include <QApplication>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QPalette>
#include <QStyleFactory>

namespace obc::theme {

QIcon icon(const QString &name)
{
    static QHash<QString, QIcon> cache;
    auto it = cache.find(name);
    if (it != cache.end())
        return *it;
    QIcon i(QStringLiteral(":/icons/%1.svg").arg(name));
    cache.insert(name, i);
    return i;
}

QPixmap forDarkTheme(const QPixmap &pm)
{
    QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32);
    double lum = 0, sat = 0, weight = 0;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const double a = qAlpha(row[x]) / 255.0;
            if (a < 0.1)
                continue;
            const QColor c = QColor::fromRgb(row[x]);
            lum += a * c.lightnessF();
            sat += a * c.hslSaturationF();
            weight += a;
        }
    }
    if (weight == 0 || lum / weight > 0.35 || sat / weight > 0.25)
        return pm;
    for (int y = 0; y < img.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x)
            row[x] = qRgba(255 - qRed(row[x]), 255 - qGreen(row[x]), 255 - qBlue(row[x]), qAlpha(row[x]));
    }
    return QPixmap::fromImage(img);
}

void apply(QApplication &app)
{
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QPalette p;
    p.setColor(QPalette::Window, kChrome);
    p.setColor(QPalette::WindowText, kText);
    p.setColor(QPalette::Base, kBase);
    p.setColor(QPalette::AlternateBase, kPanel);
    p.setColor(QPalette::ToolTipBase, kPanel);
    p.setColor(QPalette::ToolTipText, kText);
    p.setColor(QPalette::PlaceholderText, kTextDim);
    p.setColor(QPalette::Text, kText);
    p.setColor(QPalette::Button, kRaised);
    p.setColor(QPalette::ButtonText, kText);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Light, QColor(0x4a, 0x4d, 0x52));
    p.setColor(QPalette::Midlight, kRaised);
    p.setColor(QPalette::Mid, kPanel);
    p.setColor(QPalette::Dark, kBase);
    p.setColor(QPalette::Shadow, QColor(0x10, 0x12, 0x14));
    p.setColor(QPalette::Highlight, kAccent);
    p.setColor(QPalette::HighlightedText, QColor(0x10, 0x14, 0x18));
    p.setColor(QPalette::Link, kAccent);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, QColor(0x6a, 0x6e, 0x73));
    app.setPalette(p);

    QFont f = app.font();
    f.setPixelSize(12);
    app.setFont(f);

    app.setStyleSheet(QStringLiteral(R"(
QToolTip { color: #d4d7db; background: #2b2e33; border: 1px solid #424549; padding: 3px; }
QMainWindow, QMainWindow::separator { background: #36393d; }
QStatusBar { background: #25272a; color: #d4d7db; border-top: 1px solid #1e2226; min-height: 20px; }
QStatusBar QLabel#statusInfo { background: #51555b; color: #e8eaec; padding: 1px 6px; border-radius: 2px; }
QStatusBar QLabel { color: #9a9ea3; padding: 0 6px; }
QStatusBar::item { border: none; }

QMenu { background: #2b2e33; color: #d4d7db; border: 1px solid #424549; padding: 3px 0; }
QMenu::item { padding: 4px 22px 4px 26px; }
QMenu::item:selected { background: #70a5e0; color: #101418; }
QMenu::item:disabled { color: #6a6e73; }
QMenu::separator { height: 1px; background: #424549; margin: 3px 6px; }
QMenu::icon { padding-left: 6px; }

QToolButton { color: #d4d7db; background: transparent; border: 1px solid transparent; border-radius: 2px; padding: 2px; }
QToolButton:hover { background: #424549; border-color: #4f5358; }
QToolButton:pressed, QToolButton:checked { background: #1e2226; border-color: #70a5e0; }
QToolButton:disabled { color: #6a6e73; }
QToolButton::menu-indicator { image: none; width: 0; }

QWidget#topBar { background: #36393d; border-bottom: 1px solid #2b2e33; }
QToolButton#workspaceButton { border: 1px solid #70a5e0; background: #1e2226; padding: 1px 6px 1px 3px; font-weight: 600; }
QToolButton#topBarButton { padding: 2px 6px; }
QFrame#topBarSeparator, QFrame#toolSeparator { background: #4f5358; max-width: 1px; min-width: 1px; margin: 4px 2px; }

QWidget#dockToolbar { background: #36393d; }
QWidget#dockBottomBar { background: #36393d; border-top: 1px solid #2b2e33; }
QWidget#editorToolColumn { background: #36393d; }
QWidget#playbackBar { background: #36393d; }
QToolButton#viewNumber { color: #ffffff; font-weight: 600; }

QTreeView, QListView, QListWidget, QTableView {
    background: #1e2226; color: #d4d7db; border: none; outline: 0;
    selection-background-color: #86beff; selection-color: #101418;
}
QTreeView::item, QListWidget::item { padding: 1px 2px; }
QListWidget#categoryList::item:selected { background: #86beff; color: #101418; }
QHeaderView::section { background: #2b2e33; color: #9a9ea3; border: none; padding: 2px 4px; }

QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: #1e2226; color: #d4d7db; border: 1px solid #424549; border-radius: 2px; padding: 1px 4px;
    selection-background-color: #70a5e0; selection-color: #101418;
}
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: #70a5e0; }
QComboBox#pluginFilterCombo { background: #595c5f; border: none; padding: 2px 6px; }
QComboBox QAbstractItemView { background: #2b2e33; color: #d4d7db; selection-background-color: #70a5e0; }

QScrollBar:vertical { background: #1e2226; width: 10px; margin: 0; }
QScrollBar:horizontal { background: #1e2226; height: 10px; margin: 0; }
QScrollBar::handle { background: #4f5358; border-radius: 3px; min-height: 24px; min-width: 24px; margin: 2px; }
QScrollBar::handle:hover { background: #6a6e73; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }

QSplitter::handle { background: #36393d; }
QSlider::groove:horizontal { height: 4px; background: #1e2226; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #70a5e0; border-radius: 2px; }
QSlider::handle:horizontal { background: #d4d7db; width: 10px; margin: -4px 0; border-radius: 5px; }

QLabel#placeholder { color: #6a6e73; }
QLabel#sectionHeader { color: #d4d7db; padding: 3px 4px; }
QWidget#propertyColumn { background: #36393d; border-right: 1px solid #2b2e33; }
QWidget#propertyBody { background: #36393d; }
QPushButton { background: #424549; color: #d4d7db; border: 1px solid #4f5358; border-radius: 2px; padding: 3px 12px; }
QPushButton:hover { background: #4f5358; }
QPushButton:default { border-color: #70a5e0; }
QDialog { background: #36393d; }

/* --- property editors (M4) --- */
QScrollArea#propertyScroll, QScrollArea#propertyScroll > QWidget > QWidget { background: #36393d; }
QLabel#selectionCount { color: #d4d7db; }
QLabel#fieldLabel { color: #b4b8bd; }
QLabel#fieldLabel[nonDefault="true"] { color: #5da7f2; }
QLabel#axisLabel { color: #9a9ea3; padding: 0 1px; }
QLabel#axisLabel[nonDefault="true"] { color: #5da7f2; }
QLabel#subHeading { color: #d4d7db; font-weight: 600; padding-top: 4px; }
QLabel#editorNote { color: #9a9ea3; font-style: italic; }
QLabel#readOnlyValue, QLabel#infoText { color: #b4b8bd; }
QLabel#pluginTitle { color: #e8eaec; font-size: 15px; padding: 4px 0; }
QLabel#sceneTitle { color: #e8eaec; font-weight: 600; font-size: 13px; }
QLabel#sceneInfo, QLabel#assetInfo, QLabel#rowNumber, QLabel#lightType { color: #9a9ea3; }
QLabel#assetName { color: #d4d7db; }
QWidget#numberField QLineEdit#numberEdit { background: #1e2226; border: 1px solid #2b2e33; border-right: none;
    border-top-right-radius: 0; border-bottom-right-radius: 0; padding: 1px 4px; }
QWidget#numberField QLineEdit#numberEdit[mixed="true"] { background: #23474b; }
QWidget#numberField QLineEdit#numberEdit:focus { border-color: #70a5e0; }
QWidget#numberArrows { background: #1e2226; border: 1px solid #2b2e33; border-left: none; }
QToolButton#numberArrow { border: none; padding: 0; background: transparent; }
QToolButton#numberArrow:hover { background: #424549; }
QToolButton#segment, QToolButton#segmentSmall { background: #4a4d52; color: #d4d7db; border: 1px solid #4a4d52; border-radius: 2px; padding: 1px 6px; }
QToolButton#segment:hover, QToolButton#segmentSmall:hover { background: #55595e; }
QToolButton#segment:checked, QToolButton#segmentSmall:checked { background: #1e2226; border-color: #70a5e0; color: #ffffff; }
QToolButton#segment:disabled, QToolButton#segmentSmall:disabled { color: #6a6e73; background: #3d4044; border-color: #3d4044; }
QToolButton#segmentSmall { padding: 0 3px; min-width: 12px; }
QToolButton#screenButton { padding: 1px 4px; }
QToolButton#screenButton[offPixel="true"] { color: #e0705a; }
QToolButton#miniButton { color: #b4b8bd; border: none; padding: 0; }
QToolButton#miniButton:hover { background: #424549; }
QWidget#sectionBar { background: #2b2e33; border-radius: 2px; }
QLabel#sectionTitle { color: #d4d7db; font-weight: 600; }
QToolButton#sectionChevron { border: none; }
QFrame#assetSlot { background: #1e2226; border: 1px dashed #6a6e73; border-radius: 2px; }
QFrame#assetSlot[filled="true"] { border-style: solid; border-color: #4f5358; }
QFrame#assetSlot QLabel { color: #6a6e73; font-size: 18px; }
QToolButton#propertyIcon { border: 2px solid transparent; border-radius: 3px; }
QToolButton#propertyIcon:checked { border-color: #3d8fe0; background: #2b2e33; }
QFrame#listRow { background: #2b2e33; border-radius: 2px; }
QFrame#listRow[current="true"] { background: #2d4a66; }
QWidget#detailHost { background: #313438; }
QToolButton#rowButton { border: 1px solid transparent; }
QToolButton#rowButton:checked { background: #1e2226; border-color: #4f5358; }
QWidget#sceneStrip { background: #2b2e33; border-radius: 2px; }
QCheckBox::indicator { width: 13px; height: 13px; }
QPlainTextEdit#commitText { background: #1e2226; color: #d4d7db; border: 1px solid #2b2e33; }
)"));
}

QString onAirButtonStyleSheet()
{
    return QStringLiteral("QToolButton { background: %1; color: white; }").arg(kOnAirRed.name());
}

QString dockManagerStyleSheet()
{
    // ADS widgets; replaces the library's default stylesheet entirely.
    return QStringLiteral(R"(
ads--CDockContainerWidget { background: #36393d; }
ads--CDockContainerWidget > QSplitter { padding: 0; }
ads--CDockSplitter::handle { background: #36393d; }
ads--CDockContainerWidget ads--CDockSplitter::handle { background: #36393d; }
ads--CDockAreaWidget { background: #36393d; }
ads--CDockAreaTitleBar { background: #2a2c2f; min-height: 22px; max-height: 22px; border: none; }
ads--CDockAreaWidget #tabsMenuButton::menu-indicator { image: none; }
ads--CTitleBarButton { padding: 0; margin: 0 1px; border: none; background: transparent; }
ads--CTitleBarButton:hover { background: #424549; }
#tabsMenuButton { qproperty-icon: url(:/icons/menu-down.svg); qproperty-iconSize: 12px; }
#dockAreaCloseButton { qproperty-icon: url(:/icons/close.svg); qproperty-iconSize: 13px; }
#detachGroupButton { qproperty-icon: url(:/icons/float.svg); qproperty-iconSize: 13px; }

ads--CDockWidgetTab { background: #2a2c2f; border: none; padding: 0 8px; min-height: 22px; }
ads--CDockWidgetTab[activeTab="true"] { background: #36393d; }
ads--CDockWidgetTab QLabel { color: #b4b8bd; font-size: 12px; }
ads--CDockWidgetTab[activeTab="true"] QLabel { color: #ffffff; font-weight: 600; }
ads--CDockWidgetTab:hover QLabel { color: #ffffff; }
#tabCloseButton { margin-top: 1px; background: none; border: none; padding: 0; qproperty-icon: url(:/icons/close.svg); qproperty-iconSize: 10px; }
#tabCloseButton:hover { background: #424549; }

ads--CDockWidget { background: #36393d; border: none; }
QScrollArea#dockWidgetScrollArea { padding: 0; border: none; }

ads--CFloatingWidgetTitleBar { background: #2a2c2f; qproperty-maximizeIcon: url(:/icons/float.svg); qproperty-normalIcon: url(:/icons/restore.svg); }
#floatingTitleLabel { color: #d4d7db; }
#floatingTitleCloseButton, #floatingTitleMaximizeButton { qproperty-iconSize: 13px; border: none; margin: 3px; background: none; }
#floatingTitleCloseButton { qproperty-icon: url(:/icons/close.svg); }
#floatingTitleCloseButton:hover, #floatingTitleMaximizeButton:hover { background: #424549; }
)");
}

} // namespace obc::theme
