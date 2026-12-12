import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

Panel {
    id: table
    property bool singlePane: false
    signal showPlot()
    readonly property bool shortView: height < 420
    readonly property var catalog: Backend.catalog
    readonly property bool editable: Backend.online && !Backend.ratesBusy
    readonly property bool compact: width < 505
    readonly property int side: compact ? 10 : 14
    readonly property int gap: compact ? 5 : 8
    readonly property int maxWidth: 40
    readonly property int targetWidth: 54
    readonly property int actualWidth: 36

    TraceSettings { id: editor }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 1
        spacing: 0
        RowLayout {
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.preferredHeight: 54
            Layout.fillWidth: true
            Label {
                text: "变量目录"
                color: Theme.text
                font.weight: Font.DemiBold
                font.pixelSize: 16
            }
            Label { text: String(table.catalog.count); color: Theme.subtle; font.family: Theme.mono }
            Item { Layout.fillWidth: true }
            Label { text: "已选 " + table.catalog.selectedCount + " 路"; color: Theme.accent }
            ActionButton { visible: table.singlePane; text: "看曲线"; onClicked: table.showPlot() }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: table.side
            Layout.rightMargin: table.side
            Layout.bottomMargin: table.shortView ? 2 : 12
            enabled: table.editable
            spacing: 6
            ActionButton {
                compact: true
                text: "前 8 路"
                hint: "前 8 路设为 100 Hz，受各通道上限约束"
                onClicked: table.catalog.preset(8)
            }
            ActionButton {
                compact: true
                text: "全选"
                hint: "所有可订阅变量设为 100 Hz，受各通道上限约束"
                onClicked: table.catalog.preset(-1)
            }
            ActionButton { compact: true; text: "清空"; onClicked: table.catalog.preset(0) }
            Item { Layout.fillWidth: true }
            Label { text: table.width < 355 ? "Hz" : "频率单位  Hz"; color: Theme.subtle; font.pixelSize: 11 }
        }
        Rectangle {
            Layout.fillWidth: true
            visible: !table.shortView
            Layout.preferredHeight: 33
            color: Theme.raised
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: table.side
                anchors.rightMargin: table.side + 6
                spacing: table.gap
                Label {
                    Layout.fillWidth: true
                    text: table.compact ? "变量 / 单位 / 类型" : "变量"
                    font.pixelSize: 12
                    color: Theme.muted
                }
                Label { visible: !table.compact; Layout.preferredWidth: 45; text: "单位"; color: Theme.muted; font.pixelSize: 12 }
                Label { visible: !table.compact; Layout.preferredWidth: 35; text: "类型"; color: Theme.muted; font.pixelSize: 12 }
                Label {
                    Layout.preferredWidth: table.maxWidth
                    text: "上限"
                    color: Theme.muted
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: 12
                }
                Label {
                    Layout.preferredWidth: table.targetWidth
                    text: "目标"
                    color: Theme.muted
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: 12
                }
                Label {
                    Layout.preferredWidth: table.actualWidth
                    text: "生效"
                    color: Theme.muted
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: 12
                }
            }
        }
        ListView {
            id: rows
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: table.catalog
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property int sourceRow
                required property int sourceIndex
                required property string channelName
                required property string unitText
                required property string typeText
                required property int maxHz
                required property bool chosen
                required property int rateHz
                required property int activeHz
                required property color traceColor
                readonly property bool pending: (chosen ? rateHz : 0) !== activeHz
                width: rows.width
                height: table.compact ? 53 : 44
                color: rowHover.hovered ? Theme.raised : sourceRow % 2 ? "#101c29" : "transparent"
                HoverHandler { id: rowHover }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: table.side
                    anchors.rightMargin: table.side + 6
                    spacing: table.gap
                    CheckBox {
                        enabled: table.editable && row.maxHz >= 5
                        checked: row.chosen
                        padding: 0
                        Layout.preferredWidth: Theme.mobile ? 31 : 23
                        Layout.preferredHeight: Theme.mobile ? 44 : 32
                        Accessible.name: "订阅 " + row.channelName
                        onToggled: table.catalog.choose(row.sourceRow, checked)
                    }
                    Button {
                        id: styleButton
                        Layout.preferredWidth: Theme.mobile ? 30 : 20
                        Layout.preferredHeight: Theme.mobile ? 44 : 32
                        hoverEnabled: true
                        Accessible.name: row.channelName + " 曲线设置"
                        background: Rectangle {
                            color: styleButton.hovered || styleButton.visualFocus ? Theme.hover : "transparent"
                            radius: 5
                            Rectangle {
                                anchors.centerIn: parent
                                width: 11
                                height: 11
                                radius: 3
                                color: row.traceColor
                            }
                        }
                        ToolTip.visible: hovered
                        ToolTip.delay: 500
                        ToolTip.text: "调整颜色和量程"
                        onClicked: editor.configure(table.catalog, row.sourceRow)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 2
                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: row.channelName
                            textFormat: Text.PlainText
                            color: row.chosen ? Theme.text : Theme.muted
                            font.family: Theme.mono
                            font.pixelSize: 13
                            elide: Text.ElideMiddle
                            HoverHandler { id: nameHover }
                            ToolTip.visible: nameHover.hovered
                            ToolTip.delay: 500
                            ToolTip.text: "#" + row.sourceIndex + "   " + row.channelName + "  " + row.unitText
                        }
                        Text {
                            visible: table.compact
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: (row.unitText || "—") + "   ·   " + row.typeText
                            textFormat: Text.PlainText
                            color: Theme.subtle
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }
                    }
                    Text {
                        visible: !table.compact
                        Layout.preferredWidth: 45
                        text: row.unitText || "—"
                        color: Theme.muted
                        textFormat: Text.PlainText
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                    Text {
                        visible: !table.compact
                        Layout.preferredWidth: 35
                        text: row.typeText
                        color: Theme.subtle
                        font.family: Theme.mono
                        font.pixelSize: 12
                    }
                    Text {
                        Layout.preferredWidth: table.maxWidth
                        text: row.maxHz
                        horizontalAlignment: Text.AlignHCenter
                        font.family: Theme.mono
                        font.pixelSize: 12
                        color: Theme.muted
                    }
                    Field {
                        id: target
                        enabled: table.editable && row.maxHz >= 5
                        Layout.preferredWidth: table.targetWidth
                        Layout.preferredHeight: Theme.mobile ? 44 : 30
                        leftPadding: 2
                        rightPadding: 2
                        font.family: Theme.mono
                        maximumLength: 4
                        text: String(row.rateHz)
                        horizontalAlignment: TextInput.AlignHCenter
                        inputMethodHints: Qt.ImhDigitsOnly
                        Accessible.name: row.channelName + " 目标频率"
                        invalid: !/^[0-9]+$/.test(text) || Number(text) < 5
                                 || Number(text) > Math.min(row.maxHz, 1000) || Number(text) % 5 !== 0
                        onEditingFinished: {
                            if (text !== String(row.rateHz)) {
                                table.catalog.changeRate(row.sourceRow, text)
                                text = Qt.binding(function() { return String(row.rateHz) })
                            }
                        }
                    }
                    Text {
                        Layout.preferredWidth: table.actualWidth
                        text: row.activeHz ? String(row.activeHz) : "—"
                        color: row.pending ? Theme.amber : row.activeHz ? Theme.accent : Theme.subtle
                        horizontalAlignment: Text.AlignHCenter
                        font.family: Theme.mono
                        font.pixelSize: 12
                    }
                }
            }
            Label {
                visible: rows.count === 0
                anchors.centerIn: parent
                text: "设备未列出变量"
                color: Theme.subtle
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: table.shortView ? 4 : 13
            spacing: 10
            RowLayout {
                visible: !table.shortView
                Label {
                    text: table.catalog.totalRate + " / 8000 标量每秒"
                    color: table.catalog.rateError ? Theme.red : Theme.muted
                    font.pixelSize: 12
                }
                Item { Layout.fillWidth: true }
                Label {
                    text: table.catalog.pendingChanges ? "有待应用的修改" : "频率步长 5 Hz"
                    color: table.catalog.pendingChanges ? Theme.amber : Theme.subtle
                    font.pixelSize: 12
                }
            }
            Label {
                visible: !!table.catalog.rateError
                Layout.fillWidth: true
                text: table.catalog.rateError
                color: Theme.red
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            Label {
                visible: !table.catalog.rateError && Backend.serialBaud > 0
                         && table.catalog.minimumBitRate > Backend.serialBaud
                Layout.fillWidth: true
                text: "满包估算需 " + (table.catalog.minimumBitRate / 1000).toFixed(1)
                      + " kbit/s，超过 " + Backend.serialBaud + " 波特。建议降频或提高波特率。"
                color: Theme.amber
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            RowLayout {
                ActionButton {
                    enabled: table.editable && table.catalog.activeCount > 0
                    text: "取消全部订阅"
                    onClicked: Backend.cancelAll()
                }
                ActionButton {
                    Layout.fillWidth: true
                    primary: true
                    enabled: table.editable && !table.catalog.rateError
                    text: Backend.ratesBusy ? "等待响应" : "应用订阅"
                    onClicked: Backend.applyRates()
                }
            }
        }
    }
}
