import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore as Core
import QtQml.Models
import SkyWalker.Diag

Flickable {
    id: page
    property bool chassisLive: false
    property string pendingManualPort: ""
    readonly property string sourceMode: Backend.view.source || (Backend.view.mock ? "mock" : "serial")
    readonly property bool isMock: sourceMode === "mock"
    readonly property bool isSerial: sourceMode === "serial"
    readonly property bool isUdp: sourceMode === "udp"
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
            if (Backend.online && page.isSerial && page.pendingManualPort
                    && page.pendingManualPort === Backend.view.port) {
                page.rememberManualPort(page.pendingManualPort)
                page.pendingManualPort = ""
            }
        }
    }

    clip: true
    contentWidth: width
    contentHeight: Math.max(height, body.implicitHeight)
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    readonly property bool busy: Backend.connectedOrTrying
    readonly property bool small: width < 1020
    readonly property bool stacked: width < 820
    readonly property int pad: stacked ? 12 : small ? 14 : 18

    Shortcut {
        sequence: "F5"
        autoRepeat: false
        enabled: page.visible && refreshButton.visible && refreshButton.enabled
        onActivated: refreshButton.clicked()
    }

    ColumnLayout {
        id: body
        width: page.width
        height: page.contentHeight
        spacing: 14

        GridLayout {
            columns: page.stacked ? 1 : 2
            Layout.fillWidth: true
            Layout.preferredHeight: page.stacked ? implicitHeight : Math.max(implicitHeight, page.height * 0.66)
            rowSpacing: 14
            columnSpacing: 14

            Panel {
                Layout.fillWidth: true
                Layout.preferredWidth: page.stacked ? 1 : Math.max(420, page.width * 0.57)
                Layout.preferredHeight: Math.max(page.stacked ? 390 : 520,
                    modelLoader.item ? modelLoader.item.implicitHeight + 2 * modelLoader.anchors.margins : 0)
                Layout.fillHeight: !page.stacked
                Loader {
                    id: modelLoader
                    anchors.fill: parent
                    anchors.margins: page.stacked ? 10 : 14
                    active: page.chassisLive
                    asynchronous: true
                    sourceComponent: ChassisPage {}
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: page.stacked ? 1 : Math.max(330, page.width * 0.43)
                Layout.fillHeight: !page.stacked
                spacing: 14

                Panel {
                    Layout.fillWidth: true
                    Layout.minimumHeight: connectionContent.implicitHeight + 2 * page.pad
                    Layout.preferredHeight: Math.max(Layout.minimumHeight,
                        page.isSerial ? (Theme.mobile ? 286 : 318) : 254)
                    ColumnLayout {
                        id: connectionContent
                        anchors.fill: parent
                        anchors.margins: page.pad
                        spacing: 10
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "数据源连接"; color: Theme.text; font.pixelSize: 16; font.weight: Font.DemiBold }
                            Item { Layout.fillWidth: true }
                            Label {
                                text: page.isMock ? "本机仿真" : page.isUdp ? "127.0.0.1 · JSON" : "UART7 · 8N1"
                                font.pixelSize: 12
                                color: Theme.subtle
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            ActionButton {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                compact: true
                                text: "模拟设备"
                                enabled: !page.busy || page.isMock
                                checked: page.isMock
                                onClicked: Backend.setSource("mock")
                            }
                            ActionButton {
                                visible: Backend.serialAvailable
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                compact: true
                                text: Theme.mobile ? "USB 串口" : "桌面串口"
                                enabled: Backend.serialAvailable && (!page.busy || page.isSerial)
                                checked: page.isSerial
                                onClicked: Backend.setSource("serial")
                            }
                            ActionButton {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                compact: true
                                text: "UDP JSON"
                                enabled: !page.busy || page.isUdp
                                checked: page.isUdp
                                onClicked: Backend.setSource("udp")
                            }
                        }

                        Rectangle {
                            visible: page.isMock
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.max(82, mockContent.implicitHeight + 20)
                            color: Theme.field
                            radius: 8
                            ColumnLayout {
                                id: mockContent
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 4
                                Label { text: "无需外接硬件"; color: Theme.accent; font.weight: Font.DemiBold; font.pixelSize: 13 }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: "模拟全车 14 路电机状态、曲线变量与 2 个可写参数，可直接体验 3D 诊断与实时绘图。"
                                    color: Theme.muted
                                    font.pixelSize: 12
                                    lineHeight: 1.2
                                }
                            }
                        }

                        ColumnLayout {
                            visible: page.isSerial
                            Layout.fillWidth: true
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                Label { text: "端口"; color: Theme.muted; Layout.preferredWidth: 44 }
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
                                ActionButton {
                                    id: refreshButton
                                    text: "刷新"
                                    compact: true
                                    enabled: !page.busy
                                    hint: "刷新端口列表（F5）"
                                    onClicked: Backend.refreshPorts()
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                Label { text: "波特率"; color: Theme.muted; Layout.preferredWidth: 44 }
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
                                Label { text: "手填"; color: Theme.muted; Layout.preferredWidth: 44 }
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

                        ColumnLayout {
                            visible: page.isUdp
                            Layout.fillWidth: true
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                Label { text: "端口"; color: Theme.muted; Layout.preferredWidth: 44 }
                                Field {
                                    id: udpPortField
                                    Layout.fillWidth: true
                                    enabled: !page.busy
                                    text: String(Backend.view.udpPort || 9870)
                                    validator: IntValidator { bottom: 1024; top: 65535 }
                                    inputMethodHints: Qt.ImhDigitsOnly
                                    Accessible.name: "本机 UDP 监听端口"
                                    onEditingFinished: if (acceptableInput) Backend.setUdpPort(Number(text))
                                }
                                Label { text: "仅本机"; color: Theme.subtle; font.pixelSize: 12 }
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: "PlotJuggler 同类 UDP JSON（只读）：每个数据报为一个 JSON 对象，自动接入实时曲线与 3D 视图。"
                                color: Theme.muted
                                font.pixelSize: 12
                            }
                        }

                        Label {
                            id: detail
                            Layout.fillWidth: true
                            text: Backend.phase === "idle" && page.isSerial && Backend.ports.length === 0 && !Backend.view.port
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
                                text: Backend.online ? (Backend.readOnlySource ? "停止监听" : "断开连接")
                                      : page.busy ? "停止连接"
                                      : page.isMock ? "连接模拟设备"
                                      : page.isUdp ? "开始 UDP 监听" : "连接串口"
                                enabled: Backend.phase !== "closing" && (
                                    page.busy || page.isMock
                                    || (page.isUdp && udpPortField.acceptableInput)
                                    || (page.isSerial && (!!Backend.view.port || (manualPort.visible && !!manualPort.text.trim())))
                                )
                                onClicked: {
                                    if (page.busy) {
                                        Backend.disconnectDevice()
                                    } else {
                                        if (page.isUdp && udpPortField.acceptableInput)
                                            Backend.setUdpPort(Number(udpPortField.text))
                                        if (page.isSerial && manualPort.visible && manualPort.text.trim()
                                                && (manualPort.activeFocus || manualPort.text.trim() === Backend.view.port))
                                            page.chooseManualPort(manualPort.text)
                                        if (!page.isSerial)
                                            page.pendingManualPort = ""
                                        Backend.connectDevice()
                                    }
                                }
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
                    Layout.fillHeight: true
                    Layout.minimumHeight: Math.max(196, deviceContent.implicitHeight + 2 * page.pad)
                    ColumnLayout {
                        id: deviceContent
                        anchors.fill: parent
                        anchors.margins: page.pad
                        spacing: 10
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "设备信息"; color: Theme.text; font.pixelSize: 16; font.weight: Font.DemiBold }
                            Item { Layout.fillWidth: true }
                            Label {
                                text: Backend.readOnlySource ? "只读监听"
                                      : Backend.device.protocol ? "握手完成" : "等待 HELLO"
                                color: (Backend.readOnlySource || Backend.device.protocol) ? Theme.accent : Theme.subtle
                                font.pixelSize: 12
                            }
                        }
                        GridLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            columns: 2
                            columnSpacing: 14
                            rowSpacing: 8
                            Readout {
                                caption: "协议"
                                value: Backend.readOnlySource ? "UDP JSON"
                                       : Backend.device.protocol ? "SirinLink V" + Backend.device.protocol : "—"
                                tone: (Backend.readOnlySource || Backend.device.protocol) ? Theme.accent : Theme.text
                                Layout.preferredWidth: 1
                            }
                            Readout {
                                caption: "能力位  caps"
                                value: Theme.display(Backend.device.caps)
                                monospace: true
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
                            caption: Backend.readOnlySource ? "监听地址" : "设备序列号"
                            value: Theme.display(Backend.device.serial)
                            hint: Backend.device.serialHex || ""
                            monospace: true
                        }
                    }
                }
            }
        }

        GridLayout {
            columns: page.stacked ? 1 : 2
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: page.stacked ? 540 : 250
            Layout.preferredHeight: page.stacked ? 540 : 265
            rowSpacing: 14
            columnSpacing: 14
            Panel {
                Layout.fillWidth: true
                Layout.preferredWidth: page.stacked ? 1 : Math.max(352, page.width * 0.42)
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: page.pad
                    spacing: 12
                    RowLayout {
                        Label { text: "链路统计"; color: Theme.text; font.pixelSize: 16; font.weight: Font.DemiBold }
                        Item { Layout.fillWidth: true }
                        TextEdit {
                            id: statusClipboard
                            visible: false
                            textFormat: TextEdit.PlainText
                        }
                        Timer { id: statusCopyFeedback; interval: 1500 }
                        ActionButton {
                            compact: true
                            text: statusCopyFeedback.running ? "已复制" : "复制状态"
                            hint: "复制连接状态、数据源和链路统计"
                            onClicked: {
                                const source = page.isMock ? "本机仿真"
                                             : page.isUdp ? "UDP 127.0.0.1:" + (Backend.view.udpPort || 9870)
                                             : "串口 " + port.displayText + " @ " + Backend.view.baud
                                const parts = [Backend.phase, source, detail.text]
                                for (let i = 0; i < linkStats.count; ++i) {
                                    const stat = linkStats.itemAt(i)
                                    parts.push(stat.caption + "=" + stat.value)
                                }
                                statusClipboard.text = parts.filter(Boolean).join(" | ").replace(/[\r\n\u2028\u2029]+/g, " ")
                                statusClipboard.selectAll()
                                statusClipboard.copy()
                                statusClipboard.clear()
                                statusCopyFeedback.restart()
                            }
                        }
                        ActionButton {
                            compact: true
                            text: "清零设备 QoS"
                            enabled: Backend.online && !Backend.readOnlySource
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
                            id: linkStats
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
                            enabled: Backend.online && !Backend.readOnlySource
                            text: "SkyWalker"
                            maximumLength: 118
                            placeholderText: "输入回显内容"
                            onAccepted: Backend.echo(text)
                        }
                        ActionButton {
                            text: "校验回显"
                            enabled: Backend.online && !Backend.readOnlySource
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
                    spacing: 12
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
        Panel {
            Layout.fillWidth: true
            Layout.minimumHeight: mcpContent.implicitHeight + 2 * page.pad
            ColumnLayout {
                id: mcpContent
                anchors.fill: parent
                anchors.margins: page.pad
                spacing: 8
                GridLayout {
                    Layout.fillWidth: true
                    readonly property bool narrow: page.width < 460
                    id: mcpHeader
                    columns: narrow ? 2 : 3
                    columnSpacing: 12
                    Label {
                        text: "AI MCP 接口"
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        Layout.row: 0
                        Layout.column: 0
                    }
                    RowLayout {
                        Layout.row: mcpHeader.narrow ? 1 : 0
                        Layout.column: mcpHeader.narrow ? 0 : 1
                        Layout.columnSpan: mcpHeader.narrow ? 2 : 1
                        Layout.fillWidth: true
                        spacing: 10
                        Label {
                            Layout.fillWidth: true
                            text: Backend.mcpStatus
                            color: Backend.mcpRunning ? Theme.accent
                                   : Backend.mcpStatus === "未启用" ? Theme.muted : Theme.red
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                        }
                        Label {
                            visible: Backend.mcpRunning
                            text: "请求 " + Backend.mcpRequests
                            color: Theme.muted
                            font.pixelSize: 12
                        }
                    }
                    ActionButton {
                        Layout.row: 0
                        Layout.column: mcpHeader.narrow ? 1 : 2
                        Layout.alignment: Qt.AlignRight
                        text: Backend.mcpRunning ? "停止 MCP" : "启用 MCP"
                        primary: !Backend.mcpRunning
                        danger: Backend.mcpRunning
                        compact: true
                        enabled: Backend.mcpRunning || mcpPortField.acceptableInput
                        onClicked: {
                            const start = !Backend.mcpRunning
                            if (start && mcpPortField.acceptableInput)
                                Backend.setMcpPort(Number(mcpPortField.text))
                            Backend.setMcpEnabled(start)
                        }
                    }
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: page.width < 660 ? 1 : 2
                    columnSpacing: 16
                    rowSpacing: 8
                    RowLayout {
                        spacing: 8
                        Label { text: "端口"; color: Theme.muted; font.pixelSize: 12 }
                        Field {
                            id: mcpPortField
                            Layout.preferredWidth: 80
                            text: String(Backend.view.mcpPort)
                            enabled: !Backend.mcpRunning
                            invalid: !acceptableInput
                            validator: IntValidator { bottom: 1024; top: 65535; locale: "C" }
                            inputMethodHints: Qt.ImhDigitsOnly
                            maximumLength: 5
                            onEditingFinished: if (acceptableInput) Backend.setMcpPort(Number(text))
                        }
                        ActionButton {
                            text: "允许控制与写参"
                            compact: true
                            checked: Backend.view.mcpAllowWrite
                            onClicked: Backend.setMcpAllowWrite(!Backend.view.mcpAllowWrite)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Label {
                            Layout.fillWidth: true
                            text: Backend.mcpUrl
                            elide: Text.ElideMiddle
                            font.family: Theme.mono
                            font.pixelSize: 12
                            color: Theme.text
                        }
                        ActionButton {
                            compact: true
                            text: "复制地址"
                            onClicked: Backend.copyMcpUrl()
                        }
                        ActionButton {
                            compact: true
                            text: mcpCopiedTimer.running ? "已复制" : "复制配置"
                            ToolTip.visible: hovered
                            ToolTip.text: "复制 Claude / MCP 客户端 JSON 配置片段"
                            onClicked: {
                                mcpClipboard.text = JSON.stringify({
                                    mcpServers: {
                                        skywalker_diag: { type: "http", url: Backend.mcpUrl }
                                    }
                                }, null, 2)
                                mcpClipboard.selectAll()
                                mcpClipboard.copy()
                                mcpClipboard.clear()
                                mcpCopiedTimer.restart()
                            }
                            TextEdit {
                                id: mcpClipboard
                                visible: false
                                textFormat: TextEdit.PlainText
                            }
                            Timer {
                                id: mcpCopiedTimer
                                interval: 1500
                            }
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: "仅监听本机 127.0.0.1（Streamable HTTP），供 AI 客户端读取遥测、电机状态与参数；默认只读。"
                    color: Theme.subtle
                    font.pixelSize: 12
                    elide: Text.ElideRight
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
