import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import SkyWalker.Diag

Flickable {
    id: page
    readonly property var status: Backend.recording
    readonly property bool idle: status.state === "idle"
    readonly property bool recording: status.state === "recording"
    readonly property bool small: width < 960
    readonly property bool stacked: width < 700
    readonly property int pad: stacked ? 12 : small ? 17 : 23
    clip: true
    contentWidth: width
    contentHeight: Math.max(height, body.implicitHeight)
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    TextEdit {
        id: qualityClipboard
        visible: false
        textFormat: TextEdit.PlainText
    }
    Timer { id: dirCopyFeedback; interval: 1600 }

    function toggleRecording() {
        if (page.recording)
            Backend.stopRecording()
        else if (!Backend.online)
            Backend.setPage(0)
        else
            Backend.startRecording(timeLimit.minutes[timeLimit.currentIndex],
                                   sizeLimit.sizes[sizeLimit.currentIndex])
    }

    Shortcut {
        id: recordShortcut
        sequence: "Ctrl+Shift+R"
        context: Qt.WindowShortcut
        autoRepeat: false
        enabled: page.visible && page.enabled && recordButton.enabled && !folder.visible
                 && !(page.Window.activeFocusItem instanceof TextInput)
                 && !(page.Window.activeFocusItem instanceof TextEdit)
        onActivated: page.toggleRecording()
    }

    Dialogs.FolderDialog {
        id: folder
        title: "选择录制目录"
        acceptLabel: "选择"
        rejectLabel: "取消"
        onAccepted: Backend.chooseRecordFolder(selectedFolder)
    }

    ColumnLayout {
        id: body
        width: page.width
        height: page.contentHeight
        spacing: 14

        Panel {
            Layout.fillWidth: true
            Layout.preferredHeight: page.stacked ? 202 : 165
            Layout.minimumHeight: Layout.preferredHeight
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: page.pad
                spacing: 17
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 9
                    Rectangle {
                        width: 10
                        height: 10
                        radius: 5
                        color: !page.idle ? Theme.red : page.status.error ? Theme.amber : Theme.subtle
                    }
                    Label {
                        text: page.recording ? "正在录制" : page.status.state === "starting" ? "正在创建文件"
                            : page.status.state === "stopping" ? "正在写入最后一批数据"
                            : page.status.error ? "录制中断" : page.status.directory ? "录制已停止" : "准备录制"
                        color: Theme.text
                        font.weight: Font.DemiBold
                        font.pixelSize: 17
                    }
                    Item { Layout.fillWidth: true }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideRight
                        color: Backend.online ? Theme.accent : Theme.muted
                        text: Backend.online ? Backend.catalog.activeCount + " 路  ·  "
                              + Backend.catalog.activeRate + " 标量/秒" : "未连接"
                    }
                }
                GridLayout {
                    columns: page.stacked ? 3 : 4
                    columnSpacing: page.stacked ? 6 : 20
                    rowSpacing: 14
                    Layout.fillWidth: true
                    Readout {
                        caption: "录制时长"
                        value: Theme.clock(page.status.durationMs, false)
                        tone: page.recording ? Theme.red : Theme.text
                        monospace: true
                        large: !page.stacked
                        Layout.preferredWidth: 1
                    }
                    Readout {
                        caption: "样本行数"
                        value: String(page.status.rows)
                        monospace: true
                        large: !page.stacked
                        Layout.preferredWidth: 1
                    }
                    Readout {
                        caption: "CSV + 原始字节"
                        value: Theme.bytes(page.status.bytes)
                        monospace: true
                        large: !page.stacked
                        Layout.preferredWidth: 1
                    }
                    ActionButton {
                        id: recordButton
                        Layout.columnSpan: page.stacked ? 3 : 1
                        Layout.fillWidth: page.stacked
                        Layout.preferredHeight: 44
                        Layout.preferredWidth: 134
                        primary: page.idle
                        danger: !page.idle
                        text: page.idle ? (Backend.readOnlySource ? "UDP 暂不支持" : Backend.online ? "开始录制" : "前往连接") : "停止录制"
                        enabled: page.recording || (page.idle && !Backend.readOnlySource)
                        ToolTip.visible: enabled && hovered
                        ToolTip.delay: 500
                        ToolTip.text: text + " (" + recordShortcut.nativeText + ")"
                        onClicked: page.toggleRecording()
                    }
                }
            }
        }

        GridLayout {
            columns: page.stacked ? 1 : 2
            Layout.fillWidth: true
            Layout.minimumHeight: page.stacked ? 636 : 283
            Layout.preferredHeight: page.stacked ? 636 : 305
            Layout.fillHeight: true
            columnSpacing: 14
            rowSpacing: 14
            Panel {
                Layout.fillHeight: true
                Layout.fillWidth: page.stacked
                Layout.preferredWidth: page.stacked ? 1 : page.width * 0.5
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: page.pad
                    spacing: 12
                    Label { text: "写入设置"; color: Theme.text; font.weight: Font.DemiBold; font.pixelSize: 16 }
                    Label { text: Theme.mobile ? "应用录制目录" : "根目录"; color: Theme.muted; font.pixelSize: 12 }
                    RowLayout {
                        Layout.fillWidth: true
                        Field {
                            readOnly: true
                            Layout.fillWidth: true
                            text: Backend.view.recordDirectory
                            Accessible.name: "录制根目录"
                            HoverHandler { id: pathHover }
                            ToolTip.visible: pathHover.hovered
                            ToolTip.text: text
                        }
                        ActionButton {
                            visible: !Theme.mobile
                            text: "选择目录"
                            enabled: page.idle
                            onClicked: {
                                folder.currentFolder = Backend.recordFolder()
                                folder.open()
                            }
                        }
                        ActionButton {
                            compact: true
                            text: dirCopyFeedback.running ? "已复制" : "复制路径"
                            enabled: Backend.view.recordDirectory.length > 0
                            Accessible.name: "复制录制根目录路径"
                            onClicked: {
                                qualityClipboard.text = Backend.view.recordDirectory
                                qualityClipboard.selectAll()
                                qualityClipboard.copy()
                                qualityClipboard.clear()
                                dirCopyFeedback.restart()
                            }
                        }
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        rowSpacing: 6
                        columnSpacing: 14
                        Label { text: "时长上限"; color: Theme.muted; font.pixelSize: 12 }
                        Label { text: "文件总大小上限"; color: Theme.muted; font.pixelSize: 12 }
                        Choice {
                            id: timeLimit
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            enabled: page.idle
                            readonly property var minutes: [0, 1, 5, 10, 30, 60, 120]
                            model: ["不限", "1 分钟", "5 分钟", "10 分钟", "30 分钟", "1 小时", "2 小时"]
                            currentIndex: Math.max(0, minutes.indexOf(Backend.recordMinutes))
                            onActivated: function(i) { Backend.recordMinutes = minutes[i] }
                        }
                        Choice {
                            id: sizeLimit
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            enabled: page.idle
                            readonly property var sizes: [0, 10, 50, 100, 512, 1024, 4096]
                            model: ["不限", "10 MiB", "50 MiB", "100 MiB", "512 MiB", "1 GiB", "4 GiB"]
                            currentIndex: Math.max(0, sizes.indexOf(Backend.recordMiB))
                            onActivated: function(i) { Backend.recordMiB = sizes[i] }
                        }
                    }
                    Item { Layout.fillHeight: true }
                    Label {
                        Layout.fillWidth: true
                        text: Backend.online && Backend.catalog.activeCount === 0
                              ? "当前没有订阅。可以记录接收字节，订阅后才会写入遥测样本。"
                              : "每次录制新建独立目录。达到任一上限或连接中断时，自动结束本次录制。"
                        color: Backend.online && !Backend.catalog.activeCount ? Theme.amber : Theme.subtle
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                        lineHeight: 1.25
                    }
                }
            }

            Panel {
                Layout.fillHeight: true
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: page.pad
                    spacing: 8
                    Label { text: "输出文件"; color: Theme.text; font.weight: Font.DemiBold; font.pixelSize: 16 }
                    Repeater {
                        model: [
                            { file: "telemetry.csv", note: "主机时间、设备采样时间、序号、有效位和每个变量的值", tint: Theme.accent },
                            { file: "rx.bin", note: "按接收顺序保存的原始字节，包含响应和事件", tint: Theme.blue },
                            { file: "metadata.json", note: "会话来源、变量目录、订阅变化、计数和结束原因", tint: Theme.amber },
                            { file: "quality_report.json", note: "自动生成的链路与每通道采样质量报告", tint: Theme.text }
                        ]
                        delegate: RowLayout {
                            id: output
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 12
                            Rectangle {
                                width: 3
                                height: 39
                                radius: 2
                                color: output.modelData.tint
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 5
                                Text {
                                    text: output.modelData.file
                                    color: output.modelData.tint
                                    font.family: Theme.mono
                                    font.pixelSize: 14
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: output.modelData.note
                                    wrapMode: Text.Wrap
                                    color: Theme.muted
                                    font.pixelSize: 12
                                }
                            }
                        }
                    }
                }
            }
        }

        Panel {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(109, summary.implicitHeight + 34)
            Layout.minimumHeight: 109
            GridLayout {
                id: summary
                columns: page.stacked ? 1 : 2
                anchors.fill: parent
                anchors.margins: 17
                rowSpacing: 10
                columnSpacing: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 7
                    Label {
                        Layout.fillWidth: true
                        text: page.status.message || (page.idle && !page.status.directory
                              ? "本次启动后还没有录制" : "当前输出目录")
                        textFormat: Text.PlainText
                        color: page.status.error ? Theme.red : Theme.muted
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Field {
                            id: outputPath
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: page.status.directory || ""
                            placeholderText: "开始录制后将在此显示输出目录"
                            Accessible.name: "本次录制目录"
                            readOnly: true
                            font.pixelSize: 12
                            font.family: Theme.mono
                        }
                        ActionButton {
                            visible: outputPath.text.length > 0
                            text: "复制路径"
                            ToolTip.visible: hovered
                            ToolTip.delay: 500
                            ToolTip.text: outputPath.text
                            onClicked: {
                                outputPath.selectAll()
                                outputPath.copy()
                                outputPath.deselect()
                            }
                        }
                        ActionButton {
                            visible: !Theme.mobile
                            text: "打开目录"
                            Accessible.name: outputPath.text.length > 0 ? "打开本次录制目录" : "打开录制根目录"
                            onClicked: {
                                if (!Backend.openRecordDirectory(outputPath.text))
                                    ToolTip.show("无法打开录制目录", 2500)
                            }
                        }
                        ActionButton {
                            visible: !!page.status.quality
                            compact: true
                            text: "复制质量"
                            Accessible.name: "复制录制质量摘要"
                            hint: "复制下方的录制质量摘要"
                            onClicked: {
                                qualityClipboard.text = qualitySummary.text
                                qualityClipboard.selectAll()
                                qualityClipboard.copy()
                                qualityClipboard.clear()
                            }
                        }
                    }
                }
                ActionButton {
                    Layout.fillWidth: page.stacked
                    text: "回放本次录制"
                    enabled: page.idle && page.status.canReplay
                    onClicked: Backend.openLastRecording()
                }
                Label {
                    id: qualitySummary
                    readonly property var quality: page.status.quality
                    visible: !!quality
                    Layout.columnSpan: summary.columns
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    font.pixelSize: 12
                    color: Theme.muted
                    wrapMode: Text.Wrap
                    text: {
                        const q = quality
                        if (!q)
                            return ""
                        if (!q.rxBinPresent)
                            return q.csvOnlyLimitation || "缺少原始 rx.bin，无法统计外层事件序号缺口"
                        return "事件 " + q.dataV2Events + " · 缺口 " + q.missingEventSeqs
                                + " (" + (q.gapRatio * 100).toFixed(2) + "%) · COBS/CRC " + q.cobsErrors
                                + "/" + q.crcErrors + " · 最差 P99 " + q.worstP99Ms.toFixed(2) + " ms"
                    }
                }
            }
        }
    }
}
