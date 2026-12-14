import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

Item {
    id: page
    readonly property var params: Backend.parameters
    readonly property bool compact: width < 780 || height < 455
    readonly property bool small: width < 960

    Panel {
        anchors.fill: parent
        visible: !Backend.online || Backend.readOnlySource
        EmptyState {
            anchors.fill: parent
            heading: Backend.readOnlySource ? "UDP JSON 只读模式" : "等待参数目录"
            detail: Backend.readOnlySource
                    ? "当前使用本机 UDP JSON 单向推流，不支持设备参数读写。"
                    : "连接后将自动读取参数定义、当前值和设备配置状态。"
            actionText: "前往整车总览"
            onActivated: Backend.setPage(0)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        visible: Backend.online && !Backend.readOnlySource
        spacing: 13
        Panel {
            Layout.fillWidth: true
            visible: !page.compact
            Layout.preferredHeight: 92
            RowLayout {
                anchors.fill: parent
                anchors.margins: 18
                spacing: 18
                Readout {
                    Layout.preferredWidth: 1
                    caption: "参数数量"
                    value: String(page.params.count)
                    tone: Theme.accent
                    large: true
                }
                Readout {
                    Layout.preferredWidth: 1.5
                    caption: "配置布局哈希"
                    value: Theme.display(Backend.device.layoutHash)
                    monospace: true
                }
                Readout {
                    Layout.preferredWidth: 1
                    caption: "当前代数"
                    value: Theme.display(Backend.device.generation)
                    monospace: true
                }
                Readout {
                    Layout.preferredWidth: 1
                    caption: "已保存代数"
                    value: Theme.display(Backend.device.savedGeneration)
                    monospace: true
                }
                Readout {
                    Layout.preferredWidth: 1.5
                    caption: "应用标识"
                    value: Theme.display(Backend.device.applicationId)
                    monospace: true
                    hint: "兼容版本  " + Theme.display(Backend.device.compatibility)
                          + "\n存储修订  " + Theme.display(Backend.device.storageRevision)
                          + "\n已加载  " + Theme.display(Backend.device.loaded)
                          + "    默认  " + Theme.display(Backend.device.defaulted)
                          + "    忽略  " + Theme.display(Backend.device.ignored)
                }
            }
        }

        Panel {
            Layout.fillHeight: true
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 1
                spacing: 0
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: page.compact ? 8 : 17
                    Layout.rightMargin: page.compact ? 8 : 17
                    Layout.preferredHeight: 64
                    Label {
                        visible: !page.compact
                        text: "运行参数"
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                    }
                    Label {
                        visible: !page.compact
                        text: page.params.dirtyCount ? "待写入 " + page.params.dirtyCount + " 项" : ""
                        color: Theme.amber
                        font.pixelSize: 12
                    }
                    Item { Layout.fillWidth: true }
                    ActionButton {
                        text: "重新读取"
                        enabled: !Backend.paramsBusy
                        hint: "读取设备当前值，替换本地草稿"
                        onClicked: Backend.readParameters()
                    }
                    ActionButton {
                        text: "撤销修改"
                        enabled: !Backend.paramsBusy && page.params.dirtyCount > 0
                        onClicked: page.params.revert()
                    }
                    ActionButton {
                        visible: !page.compact
                        text: "保存到设备"
                        enabled: false
                    }
                    ActionButton {
                        primary: true
                        text: Backend.paramsBusy ? "同步中" : "写入修改"
                        enabled: page.params.canWrite && !Backend.paramsBusy
                        onClicked: Backend.writeParameters()
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    visible: !page.compact
                    Layout.preferredHeight: 36
                    color: Theme.raised
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 18
                        anchors.rightMargin: 24
                        spacing: 12
                        Label { Layout.fillWidth: true; text: "名称 / 稳定标识"; color: Theme.muted; font.pixelSize: 12 }
                        Label { Layout.preferredWidth: 50; text: "类型"; color: Theme.muted; font.pixelSize: 12 }
                        Label { Layout.preferredWidth: page.small ? 104 : 170; text: "范围 / 默认值"; color: Theme.muted; font.pixelSize: 12 }
                        Label { Layout.preferredWidth: page.small ? 82 : 118; text: "当前值"; color: Theme.muted; font.pixelSize: 12 }
                        Label { Layout.preferredWidth: page.small ? 140 : 185; text: "新值"; color: Theme.muted; font.pixelSize: 12 }
                        Item { Layout.preferredWidth: 81 }
                    }
                }
                ListView {
                    id: parameters
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: page.params
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        id: entry
                        required property int index
                        required property string keyName
                        required property int paramIndex
                        required property string stableId
                        required property string valueType
                        required property bool writable
                        required property string lowerText
                        required property string upperText
                        required property string defaultText
                        required property string currentText
                        required property string inputText
                        required property string inputProblem
                        required property bool modified
                        readonly property bool mode: keyName === "diag.mode" && valueType === "u32"
                        readonly property bool editEnabled: writable && !Backend.paramsBusy
                        width: parameters.width
                        height: page.compact ? 170 : 84
                        color: modified ? "#1b2c35" : "transparent"
                        Rectangle { width: parent.width; height: 1; anchors.bottom: parent.bottom; color: Theme.line }
                        Rectangle {
                            visible: entry.modified
                            width: 3
                            height: parent.height - 1
                            color: entry.inputProblem ? Theme.red : Theme.amber
                        }
                        GridLayout {
                            columns: page.compact ? 2 : 6
                            anchors.fill: parent
                            anchors.leftMargin: page.compact ? 12 : 18
                            anchors.rightMargin: page.compact ? 12 : 24
                            anchors.topMargin: page.compact ? 8 : 0
                            anchors.bottomMargin: anchors.topMargin
                            columnSpacing: 12
                            rowSpacing: 6
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 6
                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: entry.keyName
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    font.family: Theme.mono
                                    font.pixelSize: 14
                                    color: Theme.text
                                    HoverHandler { id: keyHover }
                                    ToolTip.visible: keyHover.hovered
                                    ToolTip.text: entry.keyName
                                }
                                Text {
                                    Layout.fillWidth: true
                                    elide: Text.ElideMiddle
                                    text: "#" + entry.paramIndex + "   " + entry.stableId
                                    color: Theme.subtle
                                    font.pixelSize: 12
                                    font.family: Theme.mono
                                }
                            }
                            Text {
                                Layout.preferredWidth: page.compact ? 105 : 50
                                text: entry.valueType
                                color: Theme.blue
                                font.family: Theme.mono
                                font.pixelSize: 13
                            }
                            ColumnLayout {
                                Layout.fillWidth: page.compact
                                Layout.preferredWidth: page.compact ? 1 : page.small ? 104 : 170
                                spacing: 5
                                Label {
                                    Layout.fillWidth: true
                                    text: entry.lowerText + " 至 " + entry.upperText
                                    font.pixelSize: 12
                                    color: Theme.muted
                                    elide: Text.ElideMiddle
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: "默认 " + entry.defaultText
                                    font.pixelSize: 12
                                    color: Theme.subtle
                                    elide: Text.ElideRight
                                }
                            }
                            Text {
                                Layout.preferredWidth: page.compact ? 105 : page.small ? 82 : 118
                                text: (page.compact ? "当前 " : "") + entry.currentText
                                color: Theme.text
                                font.family: Theme.mono
                                font.pixelSize: 15
                                elide: Text.ElideRight
                            }
                            Item {
                                Layout.fillWidth: page.compact
                                Layout.preferredWidth: page.compact ? 1 : page.small ? 140 : 185
                                Layout.preferredHeight: page.compact ? 44 : 38
                                enabled: entry.editEnabled
                                Choice {
                                    anchors.fill: parent
                                    visible: entry.mode
                                    model: ["0 · vofa", "1 · log", "2 · off", "3 · sirinlink"]
                                    currentIndex: entry.mode && entry.inputText !== "" ? Number(entry.inputText) : -1
                                    Accessible.name: entry.keyName
                                    onActivated: function(i) { page.params.edit(entry.index, String(i)) }
                                }
                                CheckBox {
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: entry.valueType === "bool"
                                    checked: entry.inputText === "1"
                                    text: checked ? "真" : "假"
                                    Accessible.name: entry.keyName
                                    onToggled: page.params.edit(entry.index, checked ? "1" : "0")
                                }
                                Field {
                                    anchors.fill: parent
                                    visible: !entry.mode && entry.valueType !== "bool"
                                    text: entry.inputText
                                    font.family: Theme.mono
                                    placeholderText: "未读取"
                                    invalid: !!entry.inputProblem
                                    maximumLength: 40
                                    Accessible.name: entry.keyName
                                    onTextEdited: page.params.edit(entry.index, text)
                                }
                            }
                            ActionButton {
                                Layout.preferredWidth: page.compact ? 105 : 81
                                compact: true
                                flat: true
                                text: "填入默认"
                                enabled: entry.editEnabled
                                onClicked: page.params.useDefault(entry.index)
                            }
                        }
                    }

                    EmptyState {
                        anchors.fill: parent
                        visible: parameters.count === 0
                        heading: Backend.paramsBusy ? "正在读取参数" : "没有可用的参数"
                        detail: Backend.paramResult
                    }
                }
                Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: page.compact ? 8 : 16
                    spacing: 7
                    Label {
                        Layout.fillWidth: true
                        text: page.params.validation || Backend.paramResult
                        textFormat: Text.PlainText
                        color: page.params.validation || Backend.paramError ? Theme.red : Theme.accent
                        wrapMode: Text.Wrap
                    }
                    Label {
                        visible: page.params.modeWarning
                        Layout.fillWidth: true
                        text: "切换诊断模式可能中断真实串口的 SirinLink 会话，模拟设备会保留连接。"
                        color: Theme.amber
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: page.height > 450
                        text: "写入只修改运行时参数。设备不支持 SAVE / LOAD，重启后修改可能丢失。"
                        font.pixelSize: 12
                        color: Theme.subtle
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
