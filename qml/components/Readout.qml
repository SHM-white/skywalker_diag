import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

ColumnLayout {
    id: readout
    property string caption: ""
    property string value: "—"
    property color tone: Theme.text
    property bool large: false
    property bool monospace: false
    property string hint: ""

    Layout.fillWidth: true
    Layout.minimumWidth: 0
    spacing: 6
    Text {
        Layout.fillWidth: true
        text: readout.caption
        color: Theme.subtle
        font.pixelSize: 12
        elide: Text.ElideRight
    }
    Text {
        id: number
        Layout.fillWidth: true
        text: readout.value
        textFormat: Text.PlainText
        color: readout.tone
        font.pixelSize: readout.large ? 24 : 15
        font.weight: Font.DemiBold
        font.family: readout.monospace ? Theme.mono : Qt.application.font.family
        elide: Text.ElideMiddle
        HoverHandler { id: hover }
        ToolTip.visible: hover.hovered && (number.truncated || readout.hint.length > 0)
        ToolTip.delay: 400
        ToolTip.text: readout.hint || readout.value
    }
}
