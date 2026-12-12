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
    readonly property bool compact: width < 950

    Dialogs.FileDialog {
        id: csv
        title: "选择回放 CSV"
        fileMode: Dialogs.FileDialog.OpenFile
        nameFilters: ["遥测录制 (*.csv *.CSV)"]
        acceptLabel: "打开"
        rejectLabel: "取消"
        onAccepted: Backend.loadReplay(selectedFile)
    }

    function chooseCsv() {
        csv.currentFolder = Backend.recordFolder()
        csv.open()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12
        Panel {
            Layout.fillWidth: true
            Layout.preferredHeight: 63
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                spacing: 9
                ActionButton {
                    text: "打开 CSV"
                    primary: !page.ready
                    enabled: !page.loading
                    onClicked: page.chooseCsv()
                }
                ActionButton {
                    visible: Backend.recording.canReplay
                    text: "最近录制"
                    enabled: !page.loading
                    onClicked: Backend.openLastRecording()
                }
                Label {
                    id: file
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
                ActionButton {
                    visible: !!page.playback.path || page.loading
                    compact: true
                    text: page.loading ? "取消加载" : "关闭文件"
                    onClicked: Backend.closeReplay()
                }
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
            Layout.preferredHeight: 88
            RowLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: page.compact ? 9 : 14
                ActionButton {
                    primary: true
                    text: page.playback.playing ? "暂停" : "播放"
                    enabled: !page.playback.seeking && !timeline.pressed && page.playback.durationMs > 0
                    onClicked: Backend.play(!page.playback.playing)
                }
                ActionButton {
                    text: "回到开头"
                    compact: true
                    onClicked: Backend.seek(0)
                }
                ColumnLayout {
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
                    Layout.preferredWidth: 97
                    readonly property var factors: [0.25, 0.5, 1, 1.5, 2, 4]
                    model: ["0.25 倍", "0.5 倍", "1 倍", "1.5 倍", "2 倍", "4 倍"]
                    currentIndex: factors.indexOf(page.playback.speed)
                    Accessible.name: "播放速度"
                    onActivated: function(i) { Backend.speed(factors[i]) }
                }
            }
        }
    }
}
