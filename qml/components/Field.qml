import QtQuick
import QtQuick.Controls
import SkyWalker.Diag

TextField {
    id: input
    property bool invalid: false

    implicitHeight: Theme.mobile ? 44 : 36
    implicitWidth: 152
    leftPadding: 10
    rightPadding: 10
    topPadding: 4
    bottomPadding: 4
    font.pixelSize: 13
    color: invalid ? Theme.red : Theme.text
    placeholderTextColor: Theme.subtle
    selectionColor: Theme.accent
    selectedTextColor: Theme.darkText
    selectByMouse: true
    opacity: enabled ? 1 : 0.55
    background: Rectangle {
        color: Theme.field
        radius: 6
        border.color: input.invalid ? Theme.red : input.activeFocus ? Theme.accent : Theme.line
    }
}
