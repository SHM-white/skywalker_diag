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

        GridLayout {
            id: toolbar
            readonly property bool wrap: view.width < (plot.customZoom ? 620 : 535) - (view.replay ? 75 : 0)
            columns: wrap ? 2 : 3
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.leftMargin: view.compact ? 9 : 15
            Layout.rightMargin: view.compact ? 9 : 15
            visible: !view.replay || view.height >= (wrap ? 192 : 156)
            Layout.preferredHeight: wrap ? (Theme.mobile ? 102 : 80) : 53
            columnSpacing: view.compact ? 5 : 9
            rowSpacing: 4
            RowLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: view.replay ? "回放曲线" : "实时曲线"
                    elide: Text.ElideRight
                    color: Theme.text
                    font.pixelSize: view.compact ? 14 : 16
                    font.weight: Font.DemiBold
                }
                Label {
                    visible: view.width >= (plot.customZoom ? 710 : 630)
                    text: view.catalog.visibleCount + " / " + view.catalog.activeCount + " 路"
                    font.pixelSize: 12
                    color: Theme.muted
                }
            }
            RowLayout {
                spacing: toolbar.columnSpacing
                ActionButton {
                    compact: true
                    text: Backend.view.useDeviceTime ? "设备时间" : "主机时间"
                    checked: Backend.view.useDeviceTime
                    hint: "切换主机接收时间与设备采样时间"
                    onClicked: Backend.setUseDeviceTime(!Backend.view.useDeviceTime)
                }
                ActionButton {
                    readonly property var factors: [0, 2, 3, 5, 10]
                    compact: true
                    text: "断线 " + (Backend.view.gapFactor === 0 ? "关闭" : Backend.view.gapFactor + "×")
                    hint: "采样间隔超过预期周期的指定倍数时断开曲线，点击切换倍数"
                    onClicked: Backend.setGapFactor(factors[(factors.indexOf(Backend.view.gapFactor) + 1) % factors.length])
                }
            }
            RowLayout {
                Layout.columnSpan: toolbar.wrap ? 2 : 1
                Layout.fillWidth: toolbar.wrap
                spacing: toolbar.columnSpacing
                ActionButton {
                    visible: plot.customZoom && !Backend.view.stacked
                    compact: true
                    text: view.width < 350 ? "重置" : "重置缩放"
                    hint: "恢复自动缩放（也可双击绘图区）"
                    onClicked: plot.resetZoom()
                }
                Item { visible: toolbar.wrap; Layout.fillWidth: true }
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
                    id: plot
                    width: tracks.width
                    height: tracks.height
                    y: tracks.contentY
                    catalog: view.catalog
                    stacked: Backend.view.stacked
                    replay: view.replay
                    useDeviceTime: Backend.view.useDeviceTime
                    seconds: Backend.view.seconds
                    focusRow: view.focusRow
                    verticalOffset: tracks.contentY
                    visible: view.catalog.visibleCount > 0

                    WheelHandler {
                        enabled: view.catalog.visibleCount > 0
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        onWheel: function(event) {
                            if (event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) {
                                const idx = Theme.windows.indexOf(Backend.view.seconds)
                                if (idx >= 0) {
                                    const next = event.angleDelta.y > 0
                                                 ? Math.max(0, idx - 1)
                                                 : Math.min(Theme.windows.length - 1, idx + 1)
                                    if (next !== idx)
                                        Backend.setSeconds(Theme.windows[next])
                                }
                                event.accepted = true
                                return
                            }
                            if (Backend.view.stacked) {
                                event.accepted = false
                                return
                            }
                            const normY = (point.position.y - 10) / Math.max(1, plot.height - 38)
                            const steps = event.angleDelta.y / 120.0
                            if (steps !== 0)
                                plot.zoomY(Math.pow(1.22, steps), normY)
                            event.accepted = true
                        }
                    }

                    DragHandler {
                        id: yPan
                        enabled: !Backend.view.stacked && view.catalog.visibleCount > 0
                        target: null
                        xAxis.enabled: false
                        property real lastY: 0
                        onActiveChanged: lastY = active ? translation.y : 0
                        onTranslationChanged: {
                            if (active) {
                                const dy = translation.y - lastY
                                lastY = translation.y
                                if (dy !== 0)
                                    plot.panY(dy)
                            }
                        }
                    }

                    PinchHandler {
                        id: yPinch
                        enabled: !Backend.view.stacked && view.catalog.visibleCount > 0
                        target: null
                        property real lastScale: 1.0
                        onActiveChanged: lastScale = active ? activeScale : 1.0
                        onActiveScaleChanged: {
                            if (active && lastScale > 0) {
                                const ratio = activeScale / lastScale
                                lastScale = activeScale
                                if (ratio > 0 && ratio !== 1.0) {
                                    const normY = (centroid.position.y - 10) / Math.max(1, plot.height - 38)
                                    plot.zoomY(ratio, normY)
                                }
                            }
                        }
                    }

                    TapHandler {
                        enabled: !Backend.view.stacked && plot.customZoom
                        onDoubleTapped: plot.resetZoom()
                    }
                }
            }
            EmptyState {
                anchors.fill: parent
                visible: view.catalog.visibleCount === 0
                heading: view.catalog.activeCount ? "曲线已隐藏" : "尚未订阅变量"
                detail: view.catalog.activeCount ? "点下方卡片右上角开关或「全显示」可重新显示曲线。"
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
                text: Backend.view.stacked ? "开关控制显隐，双击数值设置量程"
                         : Theme.mobile
                           ? "点卡片锁定/取消纵轴，上下滑平移，双指缩放，双击复位"
                           : "点卡片锁定/取消纵轴，滚轮缩放，上下拖平移，Ctrl+滚轮调时间"
                color: Theme.subtle
                font.pixelSize: 11
                elide: Text.ElideRight
            }
            ActionButton {
                compact: true
                implicitHeight: Theme.mobile ? 34 : 26
                leftPadding: 8
                rightPadding: 8
                text: view.catalog.visibleCount === view.catalog.activeCount ? "全隐藏" : "全显示"
                hint: view.catalog.visibleCount === view.catalog.activeCount
                      ? "隐藏全部已订阅曲线" : "显示全部已订阅曲线"
                onClicked: view.catalog.setAllTracesVisible(view.catalog.visibleCount !== view.catalog.activeCount)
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
            visible: view.catalog.activeCount > 0 && view.height >= (toolbar.wrap ? 260 : 225)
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
                required property real effectiveHz
                required property real jitterMs
                required property real p95Ms
                required property real p99Ms
                required property real maxGapMs
                required property real timeGapCount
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
                                  + "\n有效频率 " + card.effectiveHz.toFixed(1) + " Hz · 抖动 " + card.jitterMs.toFixed(2) + " ms"
                                  + "\nP95 " + card.p95Ms.toFixed(2) + " ms · P99 " + card.p99Ms.toFixed(2) + " ms"
                                  + "\n最大间隔 " + card.maxGapMs.toFixed(2) + " ms · 时间缺口 " + card.timeGapCount
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 8
                        spacing: 6
                        Button {
                            id: colorBar
                            Layout.preferredWidth: Theme.mobile ? 18 : 10
                            Layout.preferredHeight: 42
                            hoverEnabled: true
                            Accessible.name: (card.traceVisible ? "隐藏 " : "显示 ") + card.channelName
                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.NoButton
                                cursorShape: Qt.PointingHandCursor
                            }
                            background: Rectangle {
                                color: "transparent"
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: colorBar.hovered ? 6 : 4
                                    height: 36
                                    radius: 2
                                    color: card.traceVisible ? card.traceColor : "transparent"
                                    border.color: card.traceColor
                                    opacity: card.traceVisible ? 1 : 0.45
                                }
                            }
                            ToolTip.visible: hovered
                            ToolTip.delay: 300
                            ToolTip.text: card.traceVisible ? "点击隐藏曲线" : "点击显示曲线"
                            onClicked: view.catalog.toggleTrace(card.sourceRow)
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 1
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: card.channelName
                                    textFormat: Text.PlainText
                                    color: Theme.muted
                                    opacity: card.traceVisible ? 1 : 0.52
                                    font.family: Theme.mono
                                    font.pixelSize: 12
                                    elide: Text.ElideMiddle
                                    TapHandler {
                                        onTapped: view.focusRow = view.focusRow === card.sourceRow ? -1 : card.sourceRow
                                        onDoubleTapped: editor.configure(view.catalog, card.sourceRow)
                                    }
                                }
                                Button {
                                    id: visSwitch
                                    Layout.preferredWidth: Theme.mobile ? 38 : 30
                                    Layout.preferredHeight: Theme.mobile ? 24 : 18
                                    hoverEnabled: true
                                    Accessible.name: (card.traceVisible ? "隐藏 " : "显示 ") + card.channelName
                                    MouseArea {
                                        anchors.fill: parent
                                        acceptedButtons: Qt.NoButton
                                        cursorShape: Qt.PointingHandCursor
                                    }
                                    background: Rectangle {
                                        anchors.centerIn: parent
                                        width: Theme.mobile ? 34 : 28
                                        height: Theme.mobile ? 18 : 15
                                        radius: height / 2
                                        color: card.traceVisible
                                               ? Qt.rgba(card.traceColor.r, card.traceColor.g, card.traceColor.b, 0.28)
                                               : Theme.field
                                        border.color: card.traceVisible ? card.traceColor
                                                      : visSwitch.hovered ? Theme.muted : Theme.line
                                        Rectangle {
                                            width: parent.height - 5
                                            height: width
                                            radius: width / 2
                                            anchors.verticalCenter: parent.verticalCenter
                                            x: card.traceVisible ? parent.width - width - 3 : 3
                                            color: card.traceVisible ? card.traceColor : Theme.subtle
                                            Behavior on x { NumberAnimation { duration: 110; easing.type: Easing.OutCubic } }
                                        }
                                    }
                                    ToolTip.visible: hovered
                                    ToolTip.delay: 300
                                    ToolTip.text: card.traceVisible ? "曲线已开启（点击隐藏）" : "曲线已隐藏（点击显示）"
                                    onClicked: view.catalog.toggleTrace(card.sourceRow)
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                opacity: card.traceVisible ? 1 : 0.52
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
                                TapHandler {
                                    onTapped: view.focusRow = view.focusRow === card.sourceRow ? -1 : card.sourceRow
                                    onDoubleTapped: editor.configure(view.catalog, card.sourceRow)
                                }
                            }
                            Text {
                                visible: !Theme.mobile && card.hasSample && card.width >= 160
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: "P99 " + card.p99Ms.toFixed(2) + " ms"
                                font.pixelSize: 10
                                color: Theme.subtle
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }
    }
}
