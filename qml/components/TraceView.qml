import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

Panel {
    id: view
    required property var catalog
    property bool singlePane: false
    signal showChannels()
    property bool replay: false
    property int focusRow: -1
    readonly property bool compact: width < 530

    TraceSettings { id: editor }
    Connections {
        target: view.catalog
        function onModelReset() { view.focusRow = -1 }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: view.compact ? 9 : 15
            Layout.rightMargin: view.compact ? 9 : 15
            visible: !view.replay || view.height >= 156
            Layout.preferredHeight: 53
            spacing: view.compact ? 5 : 9
            Label {
                visible: view.width >= 340 || view.replay
                text: view.replay ? "回放曲线" : "实时曲线"
                color: Theme.text
                font.pixelSize: view.compact ? 14 : 16
                font.weight: Font.DemiBold
            }
            Label {
                visible: !view.compact
                text: view.catalog.visibleCount + " / " + view.catalog.activeCount + " 路"
                font.pixelSize: 12
                color: Theme.muted
            }
            Item { Layout.fillWidth: true }
            Choice {
                Layout.preferredWidth: 85
                Layout.preferredHeight: Theme.mobile ? 44 : 31
                model: ["2 秒", "5 秒", "10 秒", "20 秒", "30 秒", "60 秒"]
                currentIndex: Theme.windows.indexOf(Backend.view.seconds)
                Accessible.name: "显示时间范围"
                onActivated: function(i) { Backend.setSeconds(Theme.windows[i]) }
            }
            ActionButton {
                compact: true
                text: Backend.view.stacked ? "分轨" : "叠加"
                checked: Backend.view.stacked
                hint: Backend.view.stacked ? "切换到叠加视图" : "切换到分轨视图"
                onClicked: Backend.setStacked(!Backend.view.stacked)
            }
            ActionButton {
                visible: !view.replay
                compact: true
                text: view.singlePane ? "变量目录" : Backend.view.catalogVisible ? "收起目录" : "展开目录"
                onClicked: view.singlePane ? view.showChannels() : Backend.showCatalog(!Backend.view.catalogVisible)
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: view.height < 230 ? 86 : 132
            color: "#0b141f"

            Flickable {
                id: tracks
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: Backend.view.stacked ? Math.max(height, view.catalog.visibleCount * 88 + 38) : height
                interactive: contentHeight > height
                ScrollBar.vertical: ScrollBar { policy: tracks.interactive ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
                TracePlot {
                    width: tracks.width
                    height: tracks.height
                    y: tracks.contentY
                    catalog: view.catalog
                    stacked: Backend.view.stacked
                    replay: view.replay
                    seconds: Backend.view.seconds
                    focusRow: view.focusRow
                    verticalOffset: tracks.contentY
                    visible: view.catalog.visibleCount > 0
                }
            }
            EmptyState {
                anchors.fill: parent
                visible: view.catalog.visibleCount === 0
                heading: view.catalog.activeCount ? "曲线已隐藏" : "尚未订阅变量"
                detail: view.catalog.activeCount ? "点下方数值卡片的色块可重新显示曲线。"
                        : "勾选变量并应用订阅，或从前 8 路开始。"
                actionText: view.catalog.activeCount || view.replay || Backend.ratesBusy ? "" : "订阅前 8 路"
                onActivated: {
                    view.catalog.preset(8)
                    Backend.applyRates()
                }
            }
        }
        RowLayout {
            visible: view.catalog.activeCount > 0 && view.height >= 328
            Layout.fillWidth: true
            Layout.leftMargin: 13
            Layout.rightMargin: 13
            Layout.preferredHeight: 39
            Label {
                text: "当前值"
                color: Theme.text
                font.pixelSize: 13
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                text: Backend.view.stacked ? "色块控制显隐，双击数值设置量程"
                         : "点数值切换左轴，双击设置量程"
                color: Theme.subtle
                font.pixelSize: 11
                elide: Text.ElideRight
            }
            Label {
                visible: !view.compact && !view.replay
                text: view.catalog.activeRate + " 标量/秒"
                color: Theme.accent
                font.family: Theme.mono
                font.pixelSize: 12
            }
        }
        GridView {
            id: readouts
            visible: view.catalog.activeCount > 0 && view.height >= 225
            readonly property int cols: Math.max(2, Math.floor((view.width - 20) / 177))
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            Layout.bottomMargin: 8
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Math.ceil(count / cols), view.height > 630 ? 3 : 2) * cellHeight
            Layout.maximumHeight: Math.max(cellHeight, view.height * 0.35)
            cellWidth: width / cols
            cellHeight: 70
            model: view.catalog.activeModel
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                id: card
                required property int sourceRow
                required property string channelName
                required property string unitText
                required property string valueText
                required property bool hasSample
                required property bool validNow
                required property string sampleSequence
                required property string sampleTime
                required property color traceColor
                required property bool traceVisible
                required property bool autoRange
                required property real rangeLow
                required property real rangeHigh

                width: readouts.cellWidth
                height: readouts.cellHeight
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 3
                    radius: 7
                    color: hover.hovered ? Theme.hover : Theme.raised
                    border.color: view.focusRow === card.sourceRow && card.traceVisible
                                  ? card.traceColor : "transparent"
                    HoverHandler { id: hover }
                    ToolTip.delay: 600
                    ToolTip.visible: hover.hovered
                    ToolTip.text: card.channelName + "   " + card.unitText + "\n序号  " + card.sampleSequence
                                  + "    设备时间  " + card.sampleTime + " µs\n量程  "
                                  + (card.autoRange ? "自动" : card.rangeLow + " 至 " + card.rangeHigh)
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 8
                        spacing: 5
                        Button {
                            id: toggle
                            Layout.preferredWidth: Theme.mobile ? 32 : 17
                            Layout.preferredHeight: 42
                            Accessible.name: (card.traceVisible ? "隐藏 " : "显示 ") + card.channelName
                            background: Rectangle {
                                width: 17
                                color: "transparent"
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: toggle.hovered ? 9 : 6
                                    height: 33
                                    radius: 3
                                    color: card.traceVisible ? card.traceColor : "transparent"
                                    border.color: card.traceColor
                                }
                            }
                            onClicked: view.catalog.toggleTrace(card.sourceRow)
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 4
                            opacity: card.traceVisible ? 1 : 0.52
                            Text {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: card.channelName
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Theme.mono
                                font.pixelSize: 12
                                elide: Text.ElideMiddle
                            }
                            RowLayout {
                                spacing: 4
                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: card.valueText
                                    color: card.hasSample && !card.validNow ? Theme.amber : Theme.text
                                    font.family: Theme.mono
                                    font.weight: Font.DemiBold
                                    font.pixelSize: 17
                                    elide: Text.ElideRight
                                }
                                Text {
                                    text: card.unitText
                                    textFormat: Text.PlainText
                                    color: Theme.subtle
                                    Layout.maximumWidth: 47
                                    font.pixelSize: 11
                                    elide: Text.ElideRight
                                }
                            }
                            TapHandler {
                                onTapped: view.focusRow = card.sourceRow
                                onDoubleTapped: editor.configure(view.catalog, card.sourceRow)
                            }
                        }
                    }
                }
            }
        }
    }
}
