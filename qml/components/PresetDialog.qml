import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import SkyWalker.Diag

Popup {
    id: dialog
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    width: Math.min(540, parent.width - 20)
    height: Math.min(520, parent.height - 24)
    padding: width < 420 ? 12 : 20
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Panel { border.color: "#385066" }

    function saveCurrent() {
        if (Backend.savePreset(nameField.text))
            nameField.text = ""
    }

    Dialogs.FileDialog {
        id: importDialog
        fileMode: Dialogs.FileDialog.OpenFile
        title: "导入预设视图"
        nameFilters: ["预设或视图配置 (*.json)"]
        acceptLabel: "导入"
        rejectLabel: "取消"
        onAccepted: Backend.importPresets(selectedFile)
    }
    Dialogs.FileDialog {
        id: exportDialog
        property string targetName: ""
        fileMode: Dialogs.FileDialog.SaveFile
        title: targetName ? "导出预设 · " + targetName : "导出全部预设"
        nameFilters: ["预设配置 (*.json)"]
        defaultSuffix: "json"
        acceptLabel: "导出"
        rejectLabel: "取消"
        onAccepted: Backend.exportPreset(targetName, selectedFile)
    }

    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            Layout.fillWidth: true
            Label {
                text: "预设视图"
                color: Theme.text
                font.pixelSize: 17
                font.weight: Font.DemiBold
            }
            Item { Layout.fillWidth: true }
            ActionButton { compact: true; text: "导入"; onClicked: importDialog.open() }
            ActionButton {
                compact: true
                text: "导出全部"
                enabled: Backend.presets.length > 0
                onClicked: {
                    exportDialog.targetName = ""
                    exportDialog.open()
                }
            }
            ActionButton { compact: true; text: "关闭"; onClicked: dialog.close() }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Field {
                id: nameField
                Layout.fillWidth: true
                placeholderText: "输入预设名称（同名将覆盖）"
                maximumLength: 64
                onAccepted: dialog.saveCurrent()
            }
            ActionButton {
                primary: true
                text: "保存当前"
                enabled: nameField.text.trim().length > 0
                onClicked: dialog.saveCurrent()
            }
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            model: Backend.presets
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: preset
                required property var modelData
                width: list.width
                height: 58
                radius: 8
                color: Theme.raised
                border.color: Theme.line
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 6
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 3
                        Label {
                            Layout.fillWidth: true
                            text: preset.modelData.name
                            textFormat: Text.PlainText
                            color: Theme.text
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: preset.modelData.traceCount + " 路 · " + preset.modelData.seconds
                                  + " 秒 · " + (preset.modelData.stacked ? "分轨" : "叠加")
                            color: Theme.subtle
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }
                    }
                    ActionButton {
                        compact: true
                        primary: true
                        text: "应用"
                        onClicked: {
                            Backend.applyPreset(preset.modelData.name)
                            dialog.close()
                        }
                    }
                    ActionButton {
                        compact: true
                        text: "导出"
                        onClicked: {
                            exportDialog.targetName = preset.modelData.name
                            exportDialog.open()
                        }
                    }
                    ActionButton {
                        compact: true
                        danger: true
                        text: "删除"
                        onClicked: Backend.deletePreset(preset.modelData.name)
                    }
                }
            }
            Label {
                visible: list.count === 0
                anchors.centerIn: parent
                width: list.width
                text: "暂无预设视图，可保存当前配置或导入分享文件"
                color: Theme.muted
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }
}
