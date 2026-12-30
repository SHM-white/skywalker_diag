import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQml.Models
import SkyWalker.Diag

Panel {
    id: table
    clip: true
    property bool singlePane: false
    signal showPlot()
    readonly property bool shortView: height < 420
    readonly property var catalog: Backend.catalog
    readonly property bool editable: Backend.online && !Backend.ratesBusy && !Backend.readOnlySource
    readonly property bool compact: width < 505
    readonly property int side: compact ? 10 : 14
    readonly property int gap: compact ? 5 : 8
    readonly property int maxWidth: 40
    readonly property int targetWidth: 54
    readonly property int actualWidth: 36
    readonly property bool hasFilter: table.catalog.filterText.trim().length > 0
    readonly property bool allFilteredSelected: table.catalog.filteredSelectableCount > 0
                                                && table.catalog.filteredSelectedCount === table.catalog.filteredSelectableCount
    readonly property var quickFilters: [
        { label: "云台", query: "云台", hint: "匹配 gimbal / bigyaw / dual_yaw" },
        { label: "Pitch", query: "pitch", hint: "匹配所有 pitch 相关变量" },
        { label: "Yaw", query: "yaw", hint: "匹配所有 yaw / bigyaw / dual_yaw" },
        { label: "底盘", query: "底盘", hint: "匹配 chassis / carrier" },
        { label: "舵轮", query: "舵轮", hint: "匹配 swerve / steer / wheel / drive" },
        { label: "电机", query: "电机", hint: "匹配 motor 电流 / 转速 / 温度" },
        { label: "发射", query: "发射", hint: "匹配 shooter / fric / dial" },
        { label: "IMU", query: "imu", hint: "匹配 imu / head_imu" },
        { label: "链路", query: "链路", hint: "匹配 link / peer / vision" }
    ]

    TraceSettings { id: editor }
    DelegateModel {
        id: filteredChannels
        model: table.catalog.filteredModel
        delegate: QtObject {}
    }
    TextEdit {
        id: namesClipboard
        visible: false
        textFormat: TextEdit.PlainText
    }
    Timer { id: copyNamesFeedback; interval: 1500 }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 1
        spacing: 0
        RowLayout {
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.preferredHeight: 54
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Label {
                text: "变量目录"
                color: Theme.text
                font.weight: Font.DemiBold
                font.pixelSize: 16
            }
            Label {
                text: table.hasFilter ? (table.catalog.filteredCount + " / " + table.catalog.count)
                                      : String(table.catalog.count)
                color: table.hasFilter ? Theme.accent : Theme.subtle
                font.family: Theme.mono
            }
            Item { Layout.fillWidth: true }
            Label { text: "已选 " + table.catalog.selectedCount + " 路"; color: Theme.accent }
            ActionButton { visible: table.singlePane; text: "看曲线"; onClicked: table.showPlot() }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.leftMargin: table.side
            Layout.rightMargin: table.side
            Layout.bottomMargin: 8
            spacing: 6
            Field {
                id: searchField
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: Theme.mobile ? 40 : 32
                placeholderText: "搜索变量（云台 / pitch / 舵轮，支持空格与 |）"
                text: table.catalog.filterText
                Accessible.name: "搜索变量"
                onTextChanged: {
                    if (table.catalog.filterText !== text)
                        table.catalog.filterText = text
                }
                Keys.onEscapePressed: event => {
                    if (text.length > 0) {
                        table.catalog.filterText = ""
                        event.accepted = true
                    } else {
                        event.accepted = false
                    }
                }
            }
            ActionButton {
                compact: true
                visible: table.hasFilter
                text: "×"
                implicitWidth: Theme.mobile ? 40 : 32
                hint: "清除检索条件"
                onClicked: table.catalog.filterText = ""
            }
        }
        Flow {
            visible: !table.shortView
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.leftMargin: table.side
            Layout.rightMargin: table.side
            Layout.bottomMargin: 8
            spacing: 6
            Repeater {
                model: table.quickFilters
                delegate: ActionButton {
                    required property var modelData
                    readonly property bool activeChip: table.catalog.filterText.trim().toLowerCase()
                                                       === modelData.query.toLowerCase()
                    compact: true
                    implicitHeight: Theme.mobile ? 34 : 26
                    leftPadding: 8
                    rightPadding: 8
                    checked: activeChip
                    text: modelData.label
                    hint: modelData.hint
                    onClicked: table.catalog.filterText = activeChip ? "" : modelData.query
                }
            }
        }
        Flow {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.leftMargin: table.side
            Layout.rightMargin: table.side
            Layout.bottomMargin: table.shortView ? 2 : 10
            spacing: 6
            ActionButton {
                visible: !table.hasFilter
                enabled: table.editable
                compact: true
                text: "前 8 路"
                hint: "前 8 路按推荐频率勾选"
                onClicked: table.catalog.preset(8)
            }
            ActionButton {
                visible: !table.hasFilter
                enabled: table.editable
                compact: true
                text: "全选"
                hint: "所有可订阅变量按推荐频率勾选"
                onClicked: table.catalog.preset(-1)
            }
            ActionButton {
                visible: table.hasFilter
                compact: true
                enabled: table.editable && table.catalog.filteredSelectableCount > 0
                checked: table.allFilteredSelected
                text: table.allFilteredSelected
                      ? ("关闭匹配 (" + table.catalog.filteredSelectableCount + ")")
                      : ("开启匹配 (" + table.catalog.filteredSelectableCount + ")")
                hint: "一键开启或关闭当前检索结果中的所有变量"
                onClicked: table.catalog.toggleFilteredSelected()
            }
            ActionButton {
                visible: table.hasFilter
                compact: true
                enabled: table.editable && table.catalog.filteredSelectableCount > 0
                text: "仅选匹配"
                hint: "取消其他变量，仅勾选当前检索结果"
                onClicked: table.catalog.selectOnlyFiltered()
            }
            ActionButton { compact: true; enabled: table.editable; text: "清空"; onClicked: table.catalog.preset(0) }
            ActionButton {
                compact: true
                enabled: filteredChannels.items.count > 0
                text: copyNamesFeedback.running ? "已复制" : "复制名"
                hint: "复制当前筛选结果中的通道名（每行一个）"
                onClicked: {
                    const names = []
                    for (let i = 0; i < filteredChannels.items.count; ++i)
                        names.push(filteredChannels.items.get(i).model.channelName)
                    namesClipboard.text = names.join("\n")
                    namesClipboard.selectAll()
                    namesClipboard.copy()
                    copyNamesFeedback.restart()
                }
            }
            ActionButton {
                id: defaultRatesButton
                enabled: table.editable
                compact: true
                text: "推荐频率"
                hint: "按变量重要程度重置目标频率（核心 100 / 次要 50 / 辅助 20 / 状态 10 Hz）"
                onClicked: table.catalog.applyDefaultRates()
            }
            Label {
                height: defaultRatesButton.height
                verticalAlignment: Text.AlignVCenter
                text: table.width < 355 ? "Hz" : "频率单位  Hz"
                color: Theme.subtle
                font.pixelSize: 11
            }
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
            model: table.catalog.filteredModel
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property int index
                required property int sourceRow
                required property int sourceIndex
                required property string channelName
                required property string unitText
                required property string typeText
                required property int maxHz
                required property bool chosen
                required property int rateHz
                required property int activeHz
                required property real effectiveHz
                required property real p99Ms
                required property real maxGapMs
                required property color traceColor
                readonly property bool pending: (chosen ? rateHz : 0) !== activeHz
                width: rows.width
                height: table.compact ? 53 : 44
                color: rowHover.hovered ? Theme.raised : index % 2 ? "#101c29" : "transparent"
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
                                          + (row.activeHz > 0 ? "\n有效频率 " + row.effectiveHz.toFixed(1)
                                             + " Hz · P99 " + row.p99Ms.toFixed(2) + " ms · 最大间隔 "
                                             + row.maxGapMs.toFixed(2) + " ms" : "")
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
                text: table.hasFilter ? "没有匹配的变量" : "设备未列出变量"
                color: Theme.subtle
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: table.shortView ? 4 : 13
            spacing: 10
            RowLayout {
                Layout.minimumWidth: 0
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
                Layout.minimumWidth: 0
                visible: !Backend.readOnlySource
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
            Label {
                visible: Backend.readOnlySource
                Layout.fillWidth: true
                text: "UDP JSON 只读模式：收到数据包后自动展示全部字段，无需下发订阅。"
                color: Theme.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
        }
    }
}
