import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

Item {
    id: page
    Panel {
        anchors.fill: parent
        visible: !Backend.online
        EmptyState {
            anchors.fill: parent
            heading: Backend.connectedOrTrying ? "等待设备目录" : "先连接设备"
            detail: Backend.connectedOrTrying ? Backend.detail : "可使用内置模拟设备查看 16 路变量，也可以连接桌面串口。"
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
            Layout.preferredWidth: Math.min(Backend.view.catalogWidth, Math.max(360, page.width - 410))
            Layout.minimumWidth: 360
            visible: Backend.view.catalogVisible
        }
        Item {
            Layout.fillHeight: true
            Layout.preferredWidth: 14
            visible: Backend.view.catalogVisible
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
            Layout.minimumWidth: 380
            catalog: Backend.catalog
        }
    }
}
