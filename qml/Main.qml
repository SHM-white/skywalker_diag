import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import SkyWalker.Diag

ApplicationWindow {
    id: window
    minimumWidth: Theme.mobile ? 0 : 320
    minimumHeight: Theme.mobile ? 0 : 320
    title: "SkyWalker 诊断台 · SirinLink V2"
    color: Theme.base
    font.pixelSize: 13
    palette.window: Theme.panel
    palette.windowText: Theme.text
    palette.text: Theme.text
    palette.base: Theme.field
    palette.alternateBase: Theme.rail
    palette.button: Theme.raised
    palette.buttonText: Theme.text
    palette.light: Theme.raised
    palette.midlight: Theme.hover
    palette.mid: Theme.line
    palette.dark: Theme.subtle
    palette.shadow: "#050a10"
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.darkText
    palette.toolTipBase: Theme.raised
    palette.toolTipText: Theme.text
    palette.placeholderText: Theme.subtle

    readonly property bool compact: Theme.mobile || width < 960 || height < 600
    readonly property bool narrow: width < 1150
    readonly property int railWidth: compact ? 0 : narrow ? 126 : 164
    readonly property int edge: compact ? 8 : narrow ? 14 : 22
    readonly property var sections: ["整车总览", "实时变量", "设备参数", "数据录制", "历史回放"]
    readonly property color linkColor: Backend.online ? Theme.accent
                                       : Backend.connectedOrTrying ? Theme.amber : Theme.subtle
    readonly property bool capturing: Backend.recording.state !== "idle"
    readonly property bool hasQosWarning: {
        const s = Backend.stats
        return s.rxErrors > 0 || s.txDrops > 0 || s.gaps > 0
                || s.crc > 0 || s.cobs > 0 || s.invalid > 0
                || s.uartTxErrors > 0 || s.txQueueDrops > 0 || s.malformed > 0
    }
    property bool restoring: true

    function restoreWindow() {
        if (Theme.mobile) {
            showMaximized()
            return
        }
        restoring = true
        const prefs = Backend.view
        if (visibility === Window.Maximized && !prefs.maximized)
            showNormal()
        width = Math.max(minimumWidth, Math.min(prefs.width, Screen.desktopAvailableWidth || prefs.width))
        height = Math.max(minimumHeight, Math.min(prefs.height, Screen.desktopAvailableHeight || prefs.height))
        if (prefs.maximized)
            showMaximized()
        else
            show()
        Qt.callLater(function() { window.restoring = false })
    }

    function saveGeometry() {
        if (!restoring && (visibility === Window.Windowed || visibility === Window.Maximized))
            Backend.rememberWindow(width, height, visibility === Window.Maximized)
    }

    readonly property bool chassisPageLive: Backend.view.page === 0
        && visibility !== Window.Hidden && visibility !== Window.Minimized
        && (!Theme.mobile || Qt.application.state === Qt.ApplicationActive)
    onChassisPageLiveChanged: Backend.setChassisVisible(chassisPageLive)
    Component.onCompleted: {
        restoreWindow()
        Backend.setChassisVisible(chassisPageLive)
    }
    onWidthChanged: geometryTimer.restart()
    onHeightChanged: geometryTimer.restart()
    onVisibilityChanged: geometryTimer.restart()
    onClosing: saveGeometry()

    Timer { id: geometryTimer; interval: 140; onTriggered: window.saveGeometry() }
    Connections {
        target: Backend
        function onViewRestored() { window.restoreWindow() }
        function onNotification(message, error) {
            toast.message = message
            toast.failure = error
            toastTimer.restart()
        }
    }
    Dialogs.FileDialog {
        id: saveFile
        title: "保存视图"
        fileMode: Dialogs.FileDialog.SaveFile
        nameFilters: ["视图配置 (*.json)"]
        defaultSuffix: "json"
        acceptLabel: "保存"
        rejectLabel: "取消"
        onAccepted: {
            window.saveGeometry()
            Backend.saveView(selectedFile)
        }
    }
    Dialogs.FileDialog {
        id: openFile
        title: "载入视图"
        fileMode: Dialogs.FileDialog.OpenFile
        nameFilters: ["视图配置 (*.json)"]
        acceptLabel: "载入"
        rejectLabel: "取消"
        onAccepted: Backend.loadView(selectedFile)
    }
    PresetDialog { id: presetDialog }
    Shortcut { sequence: StandardKey.Save; onActivated: saveFile.open() }
    Shortcut { sequence: StandardKey.Open; onActivated: openFile.open() }
    Shortcut { sequence: "Ctrl+1"; onActivated: Backend.setPage(0) }
    Shortcut { sequence: "Ctrl+2"; onActivated: Backend.setPage(1) }
    Shortcut { sequence: "Ctrl+3"; onActivated: Backend.setPage(2) }
    Shortcut { sequence: "Ctrl+4"; onActivated: Backend.setPage(3) }
    Shortcut { sequence: "Ctrl+5"; onActivated: Backend.setPage(4) }

    Rectangle {
        id: rail
        visible: !window.compact
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: footerBar.top
        width: window.railWidth
        color: Theme.rail
        Rectangle { anchors.right: parent.right; height: parent.height; width: 1; color: Theme.line }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: window.narrow ? 10 : 15
            spacing: 7
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: 85
                Row {
                    id: mark
                    y: 9
                    height: 30
                    spacing: 3
                    Repeater {
                        model: [9, 17, 30, 21, 12, 19, 8]
                        delegate: Rectangle {
                            required property int modelData
                            width: 4
                            radius: 2
                            height: modelData
                            y: (30 - height) / 2
                            color: Theme.accent
                        }
                    }
                }
                Text {
                    anchors.top: mark.bottom
                    anchors.topMargin: 8
                    text: "SkyWalker"
                    color: Theme.text
                    font.pixelSize: window.narrow ? 17 : 20
                    font.weight: Font.Bold
                    font.letterSpacing: 0.3
                }
            }
            Label {
                Layout.leftMargin: 5
                Layout.bottomMargin: 5
                text: "诊断工作区"
                color: Theme.subtle
                font.pixelSize: 11
                font.letterSpacing: 1.4
            }
            Repeater {
                model: window.sections
                delegate: Button {
                    id: tab
                    required property int index
                    required property string modelData
                    readonly property bool current: Backend.view.page === index
                    text: modelData
                    hoverEnabled: true
                    Layout.fillWidth: true
                    Layout.preferredHeight: 43
                    leftPadding: window.narrow ? 8 : 12
                    rightPadding: 6
                    onClicked: Backend.setPage(index)
                    background: Rectangle {
                        radius: 8
                        color: tab.current ? Theme.accentDark : tab.hovered ? Theme.raised : "transparent"
                        border.color: tab.visualFocus ? Theme.accent : "transparent"
                    }
                    contentItem: RowLayout {
                        spacing: window.narrow ? 7 : 11
                        Text {
                            text: Theme.pad(tab.index + 1, 2)
                            color: tab.current ? Theme.accent : Theme.subtle
                            font.family: Theme.mono
                            font.pixelSize: 12
                        }
                        Label {
                            Layout.fillWidth: true
                            text: tab.text
                            color: tab.current ? Theme.accent : Theme.muted
                            font.weight: tab.current ? Font.DemiBold : Font.Normal
                            font.pixelSize: 14
                        }
                        Rectangle {
                            visible: (tab.index === 3 && window.capturing)
                                     || (tab.index === 4 && Backend.replay.playing)
                            width: 6
                            height: 6
                            radius: 3
                            color: tab.index === 3 ? Theme.red : Theme.blue
                        }
                    }
                }
            }
            Item { Layout.fillHeight: true }
            Rectangle {
                visible: window.capturing
                Layout.preferredHeight: 36
                Layout.fillWidth: true
                radius: 7
                color: "#38222e"
                RowLayout {
                    anchors.centerIn: parent
                    spacing: 6
                    Rectangle { width: 6; height: 6; radius: 3; color: Theme.red }
                    Text {
                        text: "录制  " + Theme.clock(Backend.recording.durationMs, false)
                        color: Theme.red
                        font.pixelSize: 12
                    }
                }
                TapHandler { onTapped: Backend.setPage(3) }
            }
            ActionButton {
                Layout.fillWidth: true
                Layout.preferredHeight: 38
                primary: !window.capturing && Backend.online && !Backend.readOnlySource
                danger: window.capturing
                text: window.capturing ? (Backend.recording.state === "stopping" ? "正在停止" : "停止录制") : "开始录制"
                enabled: window.capturing ? Backend.recording.state === "recording" : (Backend.online && !Backend.readOnlySource)
                hint: window.capturing ? "停止当前录制"
                      : Backend.readOnlySource ? "UDP JSON 只读源暂不支持录制"
                      : (Backend.online ? "使用当前录制设置开始录制" : "连接设备后可开始录制")
                onClicked: window.capturing ? Backend.stopRecording() : Backend.startQuickRecording()
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }
            Label {
                Layout.topMargin: 6
                text: "SirinLink V2"
                color: Theme.muted
                font.family: Theme.mono
                font.pixelSize: 13
            }
            Label {
                text: "桌面诊断台"
                color: Theme.subtle
                font.pixelSize: 12
                Layout.bottomMargin: 4
            }
        }
    }

    RowLayout {
        id: titleBar
        anchors.top: parent.top
        anchors.left: rail.right
        anchors.right: parent.right
        anchors.leftMargin: window.edge
        anchors.rightMargin: window.edge
        height: window.compact ? 52 : window.height < 750 ? 60 : 74
        spacing: 10
        Label {
            text: window.sections[Backend.view.page]
            color: Theme.text
            font.pixelSize: window.compact ? 17 : 22
            font.weight: Font.DemiBold
        }
        Item { Layout.fillWidth: true }
        Rectangle { width: 8; height: 8; radius: 4; color: window.linkColor }
        Label {
            Layout.minimumWidth: 0
            Layout.maximumWidth: window.compact ? Math.max(50, titleBar.width - 184)
                                                : Math.max(118, titleBar.width - 535)
            text: Backend.online ? Backend.endpoint : Backend.phase === "retry" ? "等待重连"
                  : Backend.connectedOrTrying ? Backend.detail : "未连接"
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            color: window.linkColor
            font.pixelSize: 13
            HoverHandler { id: connectionHover }
            ToolTip.visible: connectionHover.hovered
            ToolTip.text: Backend.detail
        }
        ActionButton {
            visible: !window.compact && Backend.view.page !== 0
            text: Backend.connectedOrTrying ? "断开" : "去连接"
            danger: Backend.connectedOrTrying
            compact: true
            enabled: Backend.phase !== "closing"
            onClicked: Backend.connectedOrTrying ? Backend.disconnectDevice() : Backend.setPage(0)
        }
        Rectangle { visible: !window.compact; Layout.leftMargin: 5; Layout.rightMargin: 5; width: 1; height: 22; color: Theme.line }
        ActionButton { visible: !window.compact; text: "预设视图"; compact: true; onClicked: presetDialog.open() }
        ActionButton { visible: !window.compact; text: "载入视图"; compact: true; onClicked: openFile.open() }
        ActionButton { visible: !window.compact; text: "保存视图"; compact: true; onClicked: saveFile.open() }
        ActionButton {
            visible: window.compact && ((Backend.online && !Backend.readOnlySource) || window.capturing)
            compact: true
            primary: !window.capturing
            danger: window.capturing
            text: window.capturing ? "停止" : "录制"
            enabled: window.capturing ? Backend.recording.state === "recording" : (Backend.online && !Backend.readOnlySource)
            onClicked: window.capturing ? Backend.stopRecording() : Backend.startQuickRecording()
        }
        ActionButton {
            visible: window.compact
            text: "视图"
            onClicked: viewMenu.open()
            Menu {
                id: viewMenu
                x: parent.width - width
                y: parent.height
                MenuItem { text: "预设视图"; onTriggered: presetDialog.open() }
                MenuItem { text: "载入视图"; onTriggered: openFile.open() }
                MenuItem { text: "保存视图"; onTriggered: saveFile.open() }
                MenuItem { text: "载入示例视图"; onTriggered: Backend.exampleView() }
            }
        }
    }

    StackLayout {
        anchors.left: rail.right
        anchors.right: parent.right
        anchors.top: titleBar.bottom
        anchors.bottom: footerBar.top
        anchors.leftMargin: window.edge
        anchors.rightMargin: window.edge
        anchors.bottomMargin: window.edge
        currentIndex: Backend.view.page
        ConnectPage { chassisLive: window.chassisPageLive }
        PlotPage {}
        ParamsPage {}
        RecordPage {}
        ReplayPage {}

    }

    Rectangle {
        id: footerBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: window.compact ? 52 : 38
        color: Theme.rail
        Rectangle { width: parent.width; height: 1; color: Theme.line }
        RowLayout {
            visible: window.compact
            anchors.fill: parent
            anchors.margins: 3
            spacing: 2
            Repeater {
                model: ["总览", "曲线", "参数", "录制", "回放"]
                delegate: ActionButton {
                    id: navButton
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    flat: true
                    text: modelData
                    checked: Backend.view.page === index
                    Accessible.name: window.sections[index]
                    onClicked: {
                        Qt.inputMethod.hide()
                        Backend.setPage(index)
                    }
                    Rectangle {
                        visible: (navButton.index === 3 && window.capturing) || (navButton.index === 4 && Backend.replay.playing)
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 5
                        width: 6
                        height: 6
                        radius: 3
                        color: navButton.index === 3 ? Theme.red : Theme.blue
                    }
                }
            }
        }
        RowLayout {
            id: qosRow
            visible: !window.compact
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 16
            spacing: window.narrow ? 9 : 16
            HoverHandler { id: qosHover }
            ToolTip.visible: qosHover.hovered && !mcpHover.hovered && !qosPopup.visible
            ToolTip.delay: 450
            ToolTip.text: summary + "\n点击“设备 QoS”查看或复制统计快照"
            readonly property string summary: {
                const s = Backend.stats
                const extended = s.hasExtendedQos
                        ? "\nUART  完成 " + s.uartTxCompleted + " · 队列丢弃 " + s.txQueueDrops
                          + " · 错误 " + s.uartTxErrors + " · 中止 " + s.uartTxAborts
                        : ""
                return "设备端  接收 " + (s.rx || 0) + " · 接收错误 " + (s.rxErrors || 0)
                        + " · 发送 " + (s.tx || 0) + " · 发送丢弃 " + (s.txDrops || 0) + extended
                        + "\n主机端  序号缺口 " + (s.gaps || 0) + " · CRC " + (s.crc || 0)
                        + " · COBS " + (s.cobs || 0) + " · 无效帧 " + (s.invalid || 0)
                        + "\n帧详情  畸形帧 " + (s.malformed || 0) + " · 坏载荷 " + (s.badPayloads || 0)
                        + " · 重复 " + (s.duplicates || 0)
                        + " · 乱序 " + (s.outOfOrder || 0) + " · 显示丢点 " + (s.displayDrops || 0)
                        + "\n连接  重试 " + (s.retries || 0) + " · 重连 " + Backend.reconnects
            }
            onVisibleChanged: if (!visible) qosPopup.close()
            Label {
                text: "设备 QoS"
                font.weight: Font.DemiBold
                color: window.hasQosWarning ? Theme.amber : Theme.muted
                font.pixelSize: 12
                Layout.fillHeight: true
                verticalAlignment: Text.AlignVCenter
                Rectangle {
                    visible: window.hasQosWarning
                    anchors.right: parent.left
                    anchors.rightMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    width: 6
                    height: 6
                    radius: 3
                    color: Theme.amber
                }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: qosPopup.open() }
            }
            Repeater {
                model: [
                    { key: "rx", caption: "接收" }, { key: "rxErrors", caption: "接收错", warn: true },
                    { key: "tx", caption: "发送" }, { key: "txDrops", caption: "丢弃", warn: true },
                    { key: "gaps", caption: "序号缺口", warn: true },
                    { key: "crc", caption: "CRC", warn: true },
                    { key: "cobs", caption: "COBS", warn: true },
                    { key: "invalid", caption: "无效", warn: true },
                    { key: "retries", caption: "重试" }
                ]
                delegate: RowLayout {
                    id: counter
                    required property var modelData
                    required property int index
                    readonly property var amount: Backend.stats[modelData.key] || 0
                    visible: !window.narrow || index < 8
                    spacing: 6
                    Rectangle {
                        visible: counter.index === 4
                        width: 1
                        height: 14
                        color: Theme.line
                        Layout.rightMargin: 5
                    }
                    Text { text: counter.modelData.caption; color: Theme.subtle; font.pixelSize: 12 }
                    Text {
                        Layout.maximumWidth: window.narrow ? 55 : 82
                        text: String(counter.amount)
                        elide: Text.ElideLeft
                        color: counter.modelData.warn && counter.amount > 0 ? Theme.amber : Theme.text
                        font.family: Theme.mono
                        font.pixelSize: 12
                    }
                }
            }
            Item { Layout.fillWidth: true }
            Label {
                text: "重连  " + Backend.reconnects
                color: Backend.reconnects > 0 ? Theme.amber : Theme.muted
                font.pixelSize: 12
            }
            Label {
                visible: Backend.mcpRunning
                text: Backend.view.mcpAllowWrite ? "MCP · 可写" : "MCP · 只读"
                color: Backend.view.mcpAllowWrite ? Theme.amber : Theme.accent
                font.pixelSize: 12
                HoverHandler { id: mcpHover }
                ToolTip.visible: mcpHover.hovered
                ToolTip.text: Backend.mcpUrl
            }
        }
        Popup {
            id: qosPopup
            x: 12
            y: -height - 6
            padding: 16
            focus: true
            onAboutToShow: snapshot.text = qosRow.summary
            background: Rectangle {
                color: Theme.panel
                border.color: Theme.line
                radius: 8
            }
            contentItem: ColumnLayout {
                spacing: 12
                Label { text: "设备 QoS 快照"; color: Theme.text; font.weight: Font.DemiBold }
                TextEdit {
                    id: snapshot
                    readOnly: true
                    selectByMouse: true
                    textFormat: TextEdit.PlainText
                    color: Theme.text
                    font.pixelSize: 13
                }
                RowLayout {
                    ActionButton {
                        text: "复制快照"
                        primary: true
                        onClicked: {
                            snapshot.selectAll()
                            snapshot.copy()
                            snapshot.deselect()
                            qosPopup.close()
                            toast.message = "已复制设备 QoS 快照"
                            toast.failure = false
                            toastTimer.restart()
                        }
                    }
                    ActionButton { text: "刷新快照"; onClicked: snapshot.text = qosRow.summary }
                    Item { Layout.fillWidth: true }
                    ActionButton { text: "关闭"; onClicked: qosPopup.close() }
                }
            }
        }
    }

    Rectangle {
        id: toast
        property string message: ""
        property bool failure: false
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: footerBar.top
        anchors.bottomMargin: 16
        width: Math.min(window.width - 50, toastLabel.implicitWidth + 36)
        height: toastLabel.implicitHeight + 22
        radius: 9
        color: failure ? "#462833" : "#143b37"
        border.color: failure ? "#91495b" : "#277566"
        visible: toastTimer.running
        z: 10
        Text {
            id: toastLabel
            anchors.centerIn: parent
            width: Math.min(implicitWidth, window.width - 86)
            wrapMode: Text.Wrap
            text: toast.message
            textFormat: Text.PlainText
            color: toast.failure ? "#ffc5cd" : "#c2f9ec"
            font.pixelSize: 13
        }
        TapHandler { onTapped: toastTimer.stop() }
        Timer { id: toastTimer; interval: toast.failure ? 5200 : 2400 }
    }
}
