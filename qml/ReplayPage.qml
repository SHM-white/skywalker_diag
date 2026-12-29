import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import SkyWalker.Diag

Item {
    id: page
    readonly property var playback: Backend.replay
    readonly property bool ready: playback.ready
    readonly property bool loading: playback.loading
    readonly property bool stacked: width < 610
    readonly property bool shortView: height < 340
    readonly property bool compact: width < 950
    readonly property bool shortcutsEnabled: page.visible && page.ready && !page.loading
            && playButton.enabled && !csv.visible && !saved.visible && !qualityReport.visible
            && !(page.Window.activeFocusItem instanceof TextInput)
            && !(page.Window.activeFocusItem instanceof TextEdit)

    function togglePlayback() {
        Backend.play(!page.playback.playing)
    }

    function seekBy(offsetMs) {
        Backend.seek(Math.max(0, Math.min(page.playback.durationMs, page.playback.positionMs + offsetMs)))
    }

    function openQualityReport() {
        qualityReport.result = Backend.analyzeCurrentReplay()
        qualityReport.open()
    }

    Shortcut {
        sequence: "Space"
        enabled: page.shortcutsEnabled
        autoRepeat: false
        onActivated: page.togglePlayback()
    }
    Shortcut {
        sequence: "Left"
        enabled: page.shortcutsEnabled
        onActivated: page.seekBy(-5000)
    }
    Shortcut {
        sequence: "Right"
        enabled: page.shortcutsEnabled
        onActivated: page.seekBy(5000)
    }
    Shortcut {
        sequence: "Home"
        enabled: page.shortcutsEnabled
        onActivated: Backend.seek(0)
    }
    Shortcut {
        sequence: "End"
        enabled: page.shortcutsEnabled
        onActivated: Backend.seek(page.playback.durationMs)
    }
    Shortcut {
        sequence: "Q"
        enabled: page.shortcutsEnabled
        autoRepeat: false
        onActivated: page.openQualityReport()
    }

    Dialogs.FileDialog {
        id: csv
        title: "选择回放 CSV"
        fileMode: Dialogs.FileDialog.OpenFile
        nameFilters: ["遥测录制 (*.csv *.CSV)"]
        acceptLabel: "打开"
        rejectLabel: "取消"
        onAccepted: Backend.loadReplay(selectedFile)
    }

    Popup {
        id: saved
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(440, parent.width - 24)
        height: Math.min(480, parent.height - 32)
        modal: true
        focus: true
        background: Panel {}
        onAboutToShow: files.model = Backend.localRecordings()
        contentItem: ColumnLayout {
            RowLayout {
                Label { text: "本机录制"; color: Theme.text; font.pixelSize: 16 }
                Item { Layout.fillWidth: true }
                ActionButton { text: "关闭"; onClicked: saved.close() }
            }
            ListView {
                id: files
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    required property var modelData
                    width: files.width
                    height: 52
                    text: modelData.name
                    onClicked: {
                        saved.close()
                        Backend.loadReplay(modelData.url)
                    }
                }
                Label { anchors.centerIn: parent; visible: !files.count; text: "暂无录制"; color: Theme.muted }
            }
        }
    }

    Popup {
        id: qualityReport
        property var result: ({})
        onClosed: copyFeedback.stop()
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(440, parent.width - 24)
        height: Math.min(260, parent.height - 32)
        modal: true
        focus: true
        background: Panel {}
        contentItem: ColumnLayout {
            RowLayout {
                Label { text: "质量报告"; color: Theme.text; font.pixelSize: 16 }
                Item { Layout.fillWidth: true }
                TextEdit {
                    id: reportClipboard
                    visible: false
                    textFormat: TextEdit.PlainText
                }
                Timer { id: copyFeedback; interval: 1500 }
                ActionButton {
                    Layout.preferredWidth: 84
                    text: copyFeedback.running ? "已复制" : "复制摘要"
                    enabled: reportMessage.text.length > 0 || reportSummary.text.length > 0
                    onClicked: {
                        reportClipboard.text = [reportMessage.text, reportSummary.text].filter(Boolean).join("\n\n")
                        reportClipboard.selectAll()
                        reportClipboard.copy()
                        reportClipboard.clear()
                        copyFeedback.restart()
                    }
                }
                ActionButton { text: "关闭"; onClicked: qualityReport.close() }
            }
            ScrollView {
                id: reportView
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                Column {
                    width: reportView.availableWidth
                    spacing: 12
                    Label {
                        id: reportMessage
                        width: parent.width
                        text: qualityReport.result.message || ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: qualityReport.result.ok ? Theme.accent : Theme.amber
                    }
                    Label {
                        id: reportSummary
                        width: parent.width
                        text: qualityReport.result.summary || ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.text
                    }
                }
            }
        }
    }

    function chooseCsv() {
        if (!Theme.mobile)
            csv.currentFolder = Backend.recordFolder()
        csv.open()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: page.shortView ? 4 : 10
        Panel {
            visible: !page.shortView || !page.ready
            Layout.fillWidth: true
            Layout.preferredHeight: toolbar.columns === 3 ? 98 : page.compact ? 54 : 63
            GridLayout {
                id: toolbar
                columns: page.width < 520 ? 3 : 7
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                columnSpacing: 9
                ActionButton {
                    text: "打开 CSV"
                    primary: !page.ready
                    enabled: !page.loading
                    onClicked: page.chooseCsv()
                }
                ActionButton {
                    visible: Theme.mobile || Backend.recording.canReplay
                    text: Theme.mobile ? "本机录制" : "最近录制"
                    enabled: !page.loading
                    onClicked: Theme.mobile ? saved.open() : Backend.openLastRecording()
                }
                ActionButton {
                    text: "质量报告"
                    compact: true
                    enabled: page.ready && !page.loading
                    HoverHandler { id: reportHover }
                    ToolTip.visible: reportHover.hovered && !Theme.mobile
                    ToolTip.text: "分析当前回放并导出 quality_report.json（Q）"
                    onClicked: page.openQualityReport()
                }
                Label {
                    id: file
                    visible: !page.stacked
                    Layout.minimumWidth: 0
                    Layout.leftMargin: 7
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    text: page.playback.path || "未选择回放文件"
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.pixelSize: 12
                    HoverHandler { id: pathHover }
                    ToolTip.visible: pathHover.hovered && file.truncated
                    ToolTip.text: file.text
                }
                TextEdit {
                    id: pathClipboard
                    visible: false
                    textFormat: TextEdit.PlainText
                }
                Timer { id: pathFeedback; interval: 1500 }
                Timer { id: stateFeedback; interval: 1500 }
                ActionButton {
                    visible: page.ready && !page.loading && !!page.playback.path
                    compact: true
                    text: pathFeedback.running ? "已复制" : "复制路径"
                    hint: "复制回放 CSV 文件路径"
                    onClicked: {
                        pathClipboard.text = page.playback.path
                        pathClipboard.selectAll()
                        pathClipboard.copy()
                        pathClipboard.clear()
                        pathFeedback.restart()
                    }
                }
                ActionButton {
                    visible: page.ready && !page.loading
                    compact: true
                    text: stateFeedback.running ? "已复制" : "复制状态"
                    hint: "复制回放状态、路径、进度和倍速"
                    onClicked: {
                        pathClipboard.text = [
                            "回放：" + (page.playback.ready ? "已就绪" : "未就绪"),
                            "状态：" + (page.playback.playing ? "播放中" : "已暂停"),
                            "路径：" + page.playback.path,
                            "进度：" + Theme.clock(page.playback.positionMs, true)
                                    + " / " + Theme.clock(page.playback.durationMs, true),
                            "倍速：" + page.playback.speed + " 倍"
                        ].join("\n")
                        pathClipboard.selectAll()
                        pathClipboard.copy()
                        pathClipboard.clear()
                        stateFeedback.restart()
                    }
                }
                ActionButton {
                    visible: !!page.playback.path || page.loading
                    compact: true
                    text: page.loading ? "取消加载" : "关闭文件"
                    onClicked: Backend.closeReplay()
                }
            }
        }

        Label {
            id: qualityBanner
            readonly property var quality: page.playback.quality
            readonly property bool warning: !!quality && (!quality.rxBinPresent
                    || quality.missingEventSeqs > 0 || quality.cobsErrors + quality.crcErrors > 0)
            visible: page.ready && !!quality
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            leftPadding: 12
            rightPadding: 12
            topPadding: page.shortView ? 4 : 7
            bottomPadding: page.shortView ? 4 : 7
            font.pixelSize: 12
            color: warning ? Theme.amber : Theme.accent
            background: Rectangle {
                radius: 7
                color: Qt.rgba(qualityBanner.color.r, qualityBanner.color.g, qualityBanner.color.b, 0.10)
            }
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: {
                const q = quality
                if (!q)
                    return ""
                if (!q.rxBinPresent)
                    return q.csvOnlyLimitation || "仅包含 telemetry.csv，缺少原始 rx.bin，无法统计 DATA_V2 外层事件序号缺口与底层 COBS/CRC 错帧。"
                return "事件 " + q.dataV2Events + " · 序号缺口 " + q.missingEventSeqs
                        + " (" + (q.gapRatio * 100).toFixed(2) + "%) · COBS/CRC " + q.cobsErrors + "/" + q.crcErrors
                        + " · 最差通道 " + Theme.display(q.worstChannel) + " P99 " + q.worstP99Ms.toFixed(2)
                        + " ms / 最大 " + q.worstMaxMs.toFixed(2) + " ms"
            }
        }

        Panel {
            Layout.fillHeight: true
            Layout.fillWidth: true
            visible: !page.ready
            EmptyState {
                anchors.fill: parent
                visible: !page.loading
                heading: page.playback.error ? "无法打开录制" : "按时间轴查看历史数据"
                detail: page.playback.error || "选择 telemetry.csv 即可加载曲线和数值。回放与实时连接独立，可以同时使用。"
                actionText: page.playback.error ? "重新选择文件"
                            : Backend.recording.canReplay ? "打开最近录制" : "前往录制"
                onActivated: {
                    if (page.playback.error)
                        page.chooseCsv()
                    else if (Backend.recording.canReplay)
                        Backend.openLastRecording()
                    else
                        Backend.setPage(3)
                }
            }
            ColumnLayout {
                anchors.centerIn: parent
                visible: page.loading
                spacing: 16
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: "正在建立时间索引  " + page.playback.progress + "%"
                    color: Theme.text
                }
                ProgressBar {
                    Layout.preferredWidth: 290
                    value: page.playback.progress / 100
                }
            }
        }

        TraceView {
            visible: page.ready
            Layout.fillHeight: true
            Layout.fillWidth: true
            catalog: Backend.replayCatalog
            replay: true
        }

        Panel {
            visible: page.ready
            Layout.fillWidth: true
            Layout.preferredHeight: page.stacked ? 112 : page.shortView ? 60 : 88
            GridLayout {
                columns: page.stacked ? 3 : page.shortView ? 5 : 4
                anchors.fill: parent
                anchors.margins: page.compact ? 6 : 14
                columnSpacing: page.compact ? 6 : 14
                rowSpacing: 4
                ActionButton {
                    id: playButton
                    Layout.row: 0
                    Layout.column: 0
                    primary: true
                    text: page.playback.playing ? "暂停" : "播放"
                    enabled: !page.playback.seeking && !timeline.pressed && page.playback.durationMs > 0
                    onClicked: page.togglePlayback()
                    HoverHandler { id: playHover }
                    ToolTip.visible: playHover.hovered && !Theme.mobile
                    ToolTip.text: "快捷键：Space 播放/暂停 · ←/→ 快退/快进 5 秒 · Home/End 首尾"
                }
                ActionButton {
                    Layout.row: 0
                    Layout.column: 1
                    text: page.shortView && page.stacked ? "关闭" : "回到开头"
                    compact: true
                    onClicked: page.shortView && page.stacked ? Backend.closeReplay() : Backend.seek(0)
                }
                ColumnLayout {
                    Layout.row: page.stacked ? 1 : 0
                    Layout.column: page.stacked ? 0 : 2
                    Layout.columnSpan: page.stacked ? 3 : 1
                    Layout.fillWidth: true
                    spacing: 1
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 6
                        Layout.rightMargin: 6
                        Label {
                            text: Theme.clock(timeline.pressed ? timeline.scrubValue : page.playback.positionMs, true)
                            color: Theme.accent
                            font.family: Theme.mono
                        }
                        Item { Layout.fillWidth: true }
                        Label {
                            visible: page.playback.seeking
                            text: "正在定位"
                            color: Theme.amber
                            font.pixelSize: 11
                        }
                        Item { Layout.fillWidth: true }
                        Label {
                            text: Theme.clock(page.playback.durationMs, true)
                            font.family: Theme.mono
                            color: Theme.muted
                        }
                    }
                    Slider {
                        id: timeline
                        Layout.fillWidth: true
                        Layout.preferredHeight: 26
                        from: 0
                        to: Math.max(0.001, page.playback.durationMs)
                        live: true
                        enabled: page.ready && page.playback.durationMs > 0
                        Accessible.name: "回放位置"
                        property real scrubValue: 0
                        property bool dragging: false
                        property bool resume: false

                        Binding {
                            target: timeline
                            property: "value"
                            value: page.playback.positionMs
                            when: !timeline.pressed
                            restoreMode: Binding.RestoreNone
                        }
                        onPressedChanged: {
                            if (pressed) {
                                dragging = true
                                scrubValue = value
                                resume = page.playback.playing
                                if (resume)
                                    Backend.play(false)
                            } else if (dragging) {
                                dragging = false
                                preview.stop()
                                Backend.seek(scrubValue)
                                if (resume && scrubValue < to)
                                    Backend.play(true)
                            }
                        }
                        onMoved: {
                            if (pressed) {
                                scrubValue = value
                                preview.restart()
                            } else {
                                Backend.seek(value)
                            }
                        }
                        Timer {
                            id: preview
                            interval: 130
                            onTriggered: if (timeline.pressed) Backend.seek(timeline.scrubValue)
                        }
                    }
                }
                Choice {
                    id: speed
                    Layout.row: 0
                    Layout.column: page.stacked ? 2 : 3
                    Layout.preferredWidth: 97
                    readonly property var factors: [0.25, 0.5, 1, 1.5, 2, 4]
                    model: ["0.25 倍", "0.5 倍", "1 倍", "1.5 倍", "2 倍", "4 倍"]
                    currentIndex: factors.indexOf(page.playback.speed)
                    Accessible.name: "播放速度"
                    onActivated: function(i) { Backend.speed(factors[i]) }
                }
                ActionButton {
                    Layout.row: 0
                    Layout.column: 4
                    visible: page.shortView && !page.stacked
                    text: "关闭"
                    onClicked: Backend.closeReplay()
                }
            }
        }
    }
}
