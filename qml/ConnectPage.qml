import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore as Core
import QtQml.Models
import SkyWalker.Diag

Flickable {
    id: page
    property string pendingManualPort: ""
    readonly property var recentManualPorts: {
        try {
            const stored = JSON.parse(portHistory.portsJson)
            return Array.isArray(stored) ? stored.filter(function(value) {
                return typeof value === "string" && value.length > 0 && value.length <= 512
            }).slice(0, 8) : []
        } catch (_) {
            return []
        }
    }

    Core.Settings {
        id: portHistory
        category: "VirtualSerial"
        property string portsJson: "[]"
    }

    function chooseManualPort(value) {
        const name = value.trim()
        if (name.length === 0 || name.length > 512)
            return
        pendingManualPort = name
        Backend.setPort(name)
    }

    function rememberManualPort(name) {
        const key = Qt.platform.os === "windows" ? name.toUpperCase() : name
        const previous = recentManualPorts.filter(function(value) {
            return (Qt.platform.os === "windows" ? value.toUpperCase() : value) !== key
        })
        portHistory.portsJson = JSON.stringify([name].concat(previous).slice(0, 8))
        portHistory.sync()
    }

    Connections {
        target: Backend
        function onConnectionChanged() {
            if (Backend.online && !page.mock && page.pendingManualPort
                    && page.pendingManualPort === Backend.view.port) {
                page.rememberManualPort(page.pendingManualPort)
                page.pendingManualPort = ""
            }
        }
    }

    UdpPanel {
        id: udpPanel
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 20, 1100)
        height: Math.min(parent.height - 20, 760)
    }
    clip: true
    contentWidth: width
    contentHeight: Math.max(height, body.implicitHeight)
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    readonly property bool mock: Backend.view.mock
    readonly property bool busy: Backend.connectedOrTrying
    readonly property bool small: width < 980
    readonly property bool stacked: width < 740
    readonly property int pad: stacked ? 12 : small ? 16 : 22

    ColumnLayout {
        id: body
        width: page.width
        height: page.contentHeight
        spacing: 14
        GridLayout {
            columns: page.stacked ? 1 : 2
            Layout.fillWidth: true
            Layout.preferredHeight: !page.stacked ? 348 : Backend.serialAvailable ? 710 : 608
            Layout.minimumHeight: Layout.preferredHeight
            rowSpacing: 14
            columnSpacing: 14
            Panel {
                Layout.fillWidth: page.stacked
                Layout.preferredHeight: Backend.serialAvailable ? 348 : 274
                Layout.preferredWidth: page.stacked ? 1 : Math.max(352, page.width * 0.42)
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: page.pad
                    spacing: 12
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: "连接方式"; color: Theme.text; font.pixelSize: 17; font.weight: Font.DemiBold }
                        Item { Layout.fillWidth: true }
                        Label {
                            text: page.mock ? "本机仿真" : "UART7  ·  8N1"
                            font.pixelSize: 12
                            color: Theme.subtle
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        visible: Backend.serialAvailable
                        ActionButton {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            text: "内置模拟设备"
                            enabled: !page.busy || page.mock
                            checked: page.mock
                            onClicked: Backend.setMock(true)
                        }
                        ActionButton {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            text: Theme.mobile ? "USB 串口" : "桌面串口"
                            enabled: Backend.serialAvailable && (!page.busy || !page.mock)
                            checked: !page.mock
                            onClicked: Backend.setMock(false)
                        }
                    }

                    Rectangle {
                        visible: page.mock
                        Layout.fillWidth: true
                        Layout.preferredHeight: 102
                        color: Theme.field
                        radius: 8
                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 13
                            spacing: 12
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Label { text: "无需外接硬件"; color: Theme.accent; font.weight: Font.DemiBold }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: "提供 16 路模拟变量和 2 个可写参数。首次连接将订阅前 8 路，每路 100 Hz。"
                                    color: Theme.muted
                                    font.pixelSize: 12
                                    lineHeight: 1.25
                                }
                            }
                            Column {
                                visible: !page.small
                                spacing: 4
                                Repeater {
                                    model: [44, 28, 54, 36, 22, 48, 34]
                                    delegate: Rectangle {
                                        required property int modelData
                                        width: modelData
                                        height: 4
                                        radius: 2
                                        color: Theme.accent
                                        opacity: modelData / 62
                                    }
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        visible: !page.mock
                        Layout.fillWidth: true
                        Layout.preferredHeight: !Theme.mobile ? 143 : 102
                        spacing: 7
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "端口"; color: Theme.muted; Layout.preferredWidth: 46 }
                            Choice {
                                id: port
                                Layout.fillWidth: true
                                enabled: !page.busy
                                model: Backend.ports
                                currentIndex: Backend.ports.indexOf(Backend.view.port)
                                displayText: Backend.view.port || "未找到串口"
                                onActivated: function(i) {
                                    page.pendingManualPort = ""
                                    Backend.setPort(textAt(i))
                                }
                            }
                            ActionButton { text: "刷新"; enabled: !page.busy; onClicked: Backend.refreshPorts() }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "波特率"; color: Theme.muted; Layout.preferredWidth: 46 }
                            Choice {
                                Layout.fillWidth: true
                                model: ["115200", "921600"]
                                enabled: !page.busy
                                currentIndex: Backend.view.baud === 115200 ? 0 : 1
                                onActivated: function(i) { Backend.setBaud(i === 0 ? 115200 : 921600) }
                            }
                            Label { text: "无流控"; color: Theme.subtle; font.pixelSize: 12 }
                        }
                        RowLayout {
                            visible: !Theme.mobile
                            Layout.fillWidth: true
                            Label { text: "手填"; color: Theme.muted; Layout.preferredWidth: 46 }
                            Field {
                                id: manualPort
                                Layout.fillWidth: true
                                enabled: !page.busy
                                maximumLength: 512
                                placeholderText: Qt.platform.os === "windows" ? "COM12" : "/dev/pts/7 或绝对路径"
                                text: Backend.ports.indexOf(Backend.view.port) < 0 ? Backend.view.port : ""
                                Accessible.name: "自定义串口名称或路径"
                                onEditingFinished: if (text.trim().length) page.chooseManualPort(text)
                            }
                            ActionButton {
                                text: "历史"
                                compact: true
                                enabled: !page.busy && page.recentManualPorts.length > 0
                                Accessible.name: "手填串口历史"
                                onClicked: recentPortsMenu.open()
                                Menu {
                                    id: recentPortsMenu
                                    x: parent.width - width
                                    y: parent.height
                                    width: Math.min(page.width - 20, 420)
                                    Instantiator {
                                        model: page.recentManualPorts
                                        delegate: MenuItem {
                                            required property string modelData
                                            text: modelData
                                            onTriggered: page.chooseManualPort(modelData)
                                        }
                                        onObjectAdded: function(index, item) { recentPortsMenu.insertItem(index, item) }
                                        onObjectRemoved: function(index, item) { recentPortsMenu.removeItem(item) }
                                    }
                                    MenuSeparator {}
                                    MenuItem {
                                        text: "清空串口历史"
                                        onTriggered: {
                                            portHistory.portsJson = "[]"
                                            portHistory.sync()
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Label {
                        id: detail
                        Layout.fillWidth: true
                        text: Backend.phase === "idle" && !page.mock && Backend.ports.length === 0 && !Backend.view.port
                              ? "未枚举到串口，请连接设备后刷新" : Backend.detail
                        textFormat: Text.PlainText
                        color: Backend.online ? Theme.accent : Backend.phase === "retry" ? Theme.amber : Theme.muted
                        maximumLineCount: 2
                        wrapMode: Text.Wrap
                        elide: Text.ElideRight
                        HoverHandler { id: detailHover }
                        ToolTip.visible: detailHover.hovered
                        ToolTip.text: detail.text
                    }
                    Item { Layout.fillHeight: true }
                    RowLayout {
                        Layout.fillWidth: true
                        ActionButton {
                            Layout.fillWidth: true
                            primary: !page.busy
                            danger: page.busy
                            text: Backend.online ? "断开连接" : page.busy ? "停止连接"
                                  : page.mock ? "连接模拟设备" : "连接串口"
                            enabled: Backend.phase !== "closing" && (page.busy || page.mock || !!Backend.view.port || (manualPort.visible && !!manualPort.text.trim()))
                            onClicked: {
                                if (page.busy) {
                                    Backend.disconnectDevice()
                                } else {
                                    if (!page.mock && manualPort.visible && manualPort.text.trim()
                                            && (manualPort.activeFocus || manualPort.text.trim() === Backend.view.port))
                                        page.chooseManualPort(manualPort.text)
                                    if (page.mock)
                                        page.pendingManualPort = ""
                                    Backend.connectDevice()
                                }
                            }
                        }
                        ActionButton {
                            visible: !page.busy
                            Layout.fillWidth: true
                            text: "UDP 曲线"
                            onClicked: udpPanel.open()
                        }
                        ActionButton {
                            visible: Backend.online
                            Layout.fillWidth: true
                            primary: true
                            text: "查看实时变量"
                            onClicked: Backend.setPage(1)
                        }
                    }
                }
            }

            Panel {
                Layout.fillWidth: true
                Layout.preferredHeight: 320
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: page.pad
                    spacing: 15
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: "设备信息"; color: Theme.text; font.pixelSize: 17; font.weight: Font.DemiBold }
                        Item { Layout.fillWidth: true }
                        Label {
                            text: Backend.device.protocol ? "握手完成" : "等待 HELLO"
                            color: Backend.device.protocol ? Theme.accent : Theme.subtle
                            font.pixelSize: 12
                        }
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        columns: 2
                        columnSpacing: 16
                        rowSpacing: 10
                        Readout {
                            caption: "协议版本"
                            value: Backend.device.protocol ? "SirinLink V" + Backend.device.protocol : "—"
                            tone: Backend.device.protocol ? Theme.accent : Theme.text
                            Layout.preferredWidth: 1
                        }
                        Readout {
                            caption: "能力位  caps"
                            value: Theme.display(Backend.device.caps)
                            monospace: true
                            Layout.preferredWidth: 1
                        }
                        Readout {
                            caption: "最大载荷"
                            value: Backend.device.maxPayload ? Backend.device.maxPayload + " B" : "—"
                            Layout.preferredWidth: 1
                        }
                        Readout {
                            caption: "发送槽 / 请求缓存"
                            value: Backend.device.protocol ? Backend.device.slots + " / " + Backend.device.cache : "—"
                            Layout.preferredWidth: 1
                        }
                        Readout {
                            caption: "变量目录哈希"
                            value: Theme.display(Backend.device.catalogHash)
                            monospace: true
                            Layout.preferredWidth: 1
                        }
                        Readout {
                            caption: "配置布局哈希"
                            value: Theme.display(Backend.device.layoutHash)
                            monospace: true
                            Layout.preferredWidth: 1
                        }
                    }
                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
                    Readout {
                        caption: "设备序列号"
                        value: Theme.display(Backend.device.serial)
                        hint: Backend.device.serialHex || ""
                        monospace: true
                    }
                }
            }
        }

        GridLayout {
            columns: page.stacked ? 1 : 2
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: page.stacked ? 594 : 265
            Layout.preferredHeight: page.stacked ? 594 : 290
            rowSpacing: 14
            columnSpacing: 14
            Panel {
                Layout.fillWidth: page.stacked
                Layout.preferredWidth: page.stacked ? 1 : Math.max(352, page.width * 0.42)
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: page.pad
                    spacing: 12
                    RowLayout {
                        Label { text: "链路统计"; color: Theme.text; font.pixelSize: 16; font.weight: Font.DemiBold }
                        Item { Layout.fillWidth: true }
                        ActionButton {
                            compact: true
                            text: "清零设备 QoS"
                            enabled: Backend.online
                            hint: "只清除设备收发计数，主机统计按会话累计"
                            onClicked: Backend.resetQos()
                        }
                    }
                    GridLayout {
                        columns: 3
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        rowSpacing: 12
                        columnSpacing: 8
                        Repeater {
                            model: [
                                { title: "解码帧", key: "frames" }, { title: "遥测包", key: "events" },
                                { title: "显示丢点", key: "displayDrops" }, { title: "结构错误", key: "malformed" },
                                { title: "载荷错误", key: "badPayloads" }, { title: "请求超时", key: "timeouts" }
                            ]
                            delegate: Readout {
                                required property var modelData
                                Layout.preferredWidth: 1
                                caption: modelData.title
                                value: String(Backend.stats[modelData.key] || 0)
                                monospace: true
                            }
                        }
                    }
                    RowLayout {
                        Field {
                            id: echo
                            Layout.fillWidth: true
                            enabled: Backend.online
                            text: "SkyWalker"
                            maximumLength: 118
                            placeholderText: "输入回显内容"
                            onAccepted: Backend.echo(text)
                        }
                        ActionButton {
                            text: "校验回显"
                            enabled: Backend.online
                            onClicked: Backend.echo(echo.text)
                        }
                    }
                }
            }
            Panel {
                Layout.fillHeight: true
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: page.pad
                    spacing: 13
                    RowLayout {
                        Label { text: "会话记录"; font.pixelSize: 16; font.weight: Font.DemiBold; color: Theme.text }
                        Item { Layout.fillWidth: true }
                        Label { text: "最新在前"; color: Theme.subtle; font.pixelSize: 12 }
                    }
                    ListView {
                        id: entries
                        Layout.fillHeight: true
                        Layout.fillWidth: true
                        model: Backend.journal
                        spacing: 10
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}
                        delegate: RowLayout {
                            id: line
                            required property string modelData
                            required property int index
                            width: entries.width - 12
                            spacing: 10
                            Text {
                                text: line.modelData.slice(0, 8)
                                color: Theme.subtle
                                font.family: Theme.mono
                                font.pixelSize: 12
                                Layout.alignment: Qt.AlignTop
                            }
                            Label {
                                Layout.fillWidth: true
                                text: line.modelData.slice(10)
                                textFormat: Text.PlainText
                                color: line.index === 0 ? Theme.accent : Theme.muted
                                font.pixelSize: 13
                                wrapMode: Text.Wrap
                            }
                        }
                        Label {
                            visible: entries.count === 0
                            anchors.centerIn: parent
                            text: "连接后的协议消息会显示在这里"
                            color: Theme.subtle
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: "本地视图  ·  " + Backend.configPath
                elide: Text.ElideMiddle
                color: Theme.subtle
                font.pixelSize: 12
                textFormat: Text.PlainText
                HoverHandler { id: pathHover }
                ToolTip.visible: pathHover.hovered
                ToolTip.text: Backend.configPath
            }
            ActionButton {
                compact: true
                flat: true
                text: "载入示例视图"
                onClicked: Backend.exampleView()
            }
        }
    }
}
