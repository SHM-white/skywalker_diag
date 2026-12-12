import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

Item {
    id: page
    readonly property bool singlePane: width < 790 || height < 420
    property bool choosing: false
    Panel {
        anchors.fill: parent
        visible: !Backend.online
        EmptyState {
            anchors.fill: parent
            heading: Backend.connectedOrTrying ? "等待设备目录" : "先连接设备"
            detail: Backend.connectedOrTrying ? Backend.detail
                    : !Backend.serialAvailable ? "连接内置模拟设备即可查看 16 路变量。" : "可使用内置模拟设备查看 16 路变量，也可以连接桌面串口。"
            actionText: "前往设备连接"
            onActivated: Backend.setPage(0)
        }
    }
    RowLayout {
        anchors.fill: parent
        spacing: 0
        visible: Backend.online
        ChannelTable {
            id: channels
            Layout.fillHeight: true
            Layout.fillWidth: page.singlePane
            Layout.preferredWidth: page.singlePane ? 1 : Math.min(Backend.view.catalogWidth, Math.max(360, page.width - 410))
            Layout.minimumWidth: page.singlePane ? 0 : 360
            visible: page.singlePane ? page.choosing : Backend.view.catalogVisible
            singlePane: page.singlePane
            onShowPlot: page.choosing = false
        }
        Item {
            Layout.fillHeight: true
            Layout.preferredWidth: 14
            visible: !page.singlePane && Backend.view.catalogVisible
            Rectangle {
                anchors.centerIn: parent
                width: 3
                radius: 2
                height: 46
                color: resize.containsMouse || resize.pressed ? Theme.accent : Theme.line
            }
            MouseArea {
                id: resize
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.SplitHCursor
                property real startX: 0
                property int startWidth: 0
                onPressed: function(mouse) {
                    startX = mapToItem(page, mouse.x, mouse.y).x
                    startWidth = channels.width
                }
                onPositionChanged: function(mouse) {
                    if (pressed) {
                        const delta = mapToItem(page, mouse.x, mouse.y).x - startX
                        Backend.setCatalogWidth(Math.round(Math.min(page.width - 410, startWidth + delta)))
                    }
                }
                onDoubleClicked: Backend.setCatalogWidth(460)
            }
        }
        TraceView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: page.singlePane ? 0 : 380
            visible: !page.singlePane || !page.choosing
            singlePane: page.singlePane
            onShowChannels: page.choosing = true
            catalog: Backend.catalog
        }
    }
}
