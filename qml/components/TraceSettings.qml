import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

Popup {
    id: editor
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    width: Math.min(402, parent.width - 16)
    height: Math.min(parent.height - 16, fields.implicitHeight + padding * 2)
    padding: width < 390 ? 12 : 22
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Panel { border.color: "#385066" }

    property var catalog: null
    property int row: -1
    property string channel: ""
    property string unit: ""
    property string problem: ""
    readonly property bool colorValid: /^#[0-9a-fA-F]{6}$/.test(colorCode.text)

    function configure(model, sourceRow) {
        const data = model.settings(sourceRow)
        if (!data.name)
            return
        catalog = model
        row = sourceRow
        channel = data.name
        unit = data.unit
        colorCode.text = data.color
        automatic.checked = data.automatic
        low.text = data.low
        high.text = data.high
        problem = ""
        open()
    }

    function apply() {
        if (!catalog || catalog.settings(row).name !== channel) {
            close()
            return
        }
        if (!colorValid || !catalog.setStyle(row, colorCode.text, automatic.checked, low.text, high.text)) {
            problem = "请使用 #RRGGBB 颜色，并确保上限大于下限"
            return
        }
        close()
    }

    contentItem: ScrollView {
        id: scroll
        clip: true
        contentWidth: availableWidth
        ColumnLayout {
            id: fields
            width: scroll.availableWidth
            spacing: 14
            Label { text: "曲线设置"; color: Theme.text; font.pixelSize: 18; font.weight: Font.DemiBold }
            Label {
                Layout.fillWidth: true
                text: editor.channel + (editor.unit ? "  ·  " + editor.unit : "")
                textFormat: Text.PlainText
                elide: Text.ElideRight
                font.family: Theme.mono
                color: Theme.muted
            }
            RowLayout {
                Label { text: "线条颜色"; color: Theme.muted }
                Item { Layout.fillWidth: true }
                Rectangle {
                    width: 28
                    height: 5
                    radius: 2
                    color: editor.colorValid ? colorCode.text : Theme.line
                }
                Field {
                    id: colorCode
                    maximumLength: 7
                    invalid: !editor.colorValid
                    font.family: Theme.mono
                    Layout.preferredWidth: 106
                    Accessible.name: "十六进制颜色"
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 8
                rowSpacing: 7
                columnSpacing: 7
                Repeater {
                    model: Theme.swatches
                    delegate: Button {
                        id: swatch
                        required property string modelData
                        Layout.fillWidth: true
                        Layout.preferredHeight: 29
                        Layout.preferredWidth: 1
                        Accessible.name: "选择颜色 " + modelData
                        background: Rectangle {
                            color: swatch.modelData
                            radius: 5
                            border.width: swatch.visualFocus || swatch.modelData === colorCode.text.toLowerCase() ? 3 : 0
                            border.color: Theme.text
                        }
                        onClicked: colorCode.text = modelData
                    }
                }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
            CheckBox {
                id: automatic
                text: "根据可见数据自动缩放"
                leftPadding: 0
            }
            RowLayout {
                enabled: !automatic.checked
                Layout.fillWidth: true
                spacing: 9
                Label { text: "下限"; color: Theme.muted }
                Field { id: low; Layout.fillWidth: true; Layout.preferredWidth: 1; Accessible.name: "纵轴下限" }
                Label { text: "上限"; color: Theme.muted }
                Field { id: high; Layout.fillWidth: true; Layout.preferredWidth: 1; Accessible.name: "纵轴上限" }
            }
            Label {
                visible: !!editor.problem
                Layout.fillWidth: true
                text: editor.problem
                color: Theme.red
                wrapMode: Text.Wrap
                font.pixelSize: 12
            }
            RowLayout {
                Layout.topMargin: 6
                Item { Layout.fillWidth: true }
                ActionButton { text: "取消"; onClicked: editor.close() }
                ActionButton { text: "应用设置"; primary: true; onClicked: editor.apply() }
            }
        }
    }
}
