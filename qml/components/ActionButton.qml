import QtQuick
import QtQuick.Controls
import SkyWalker.Diag

Button {
    id: button
    property bool primary: false
    property bool danger: false
    property bool compact: false
    property string hint: ""

    implicitWidth: Math.max(48, label.implicitWidth + leftPadding + rightPadding)
    implicitHeight: Theme.mobile ? 44 : compact ? 30 : 36
    leftPadding: Theme.mobile ? 9 : compact ? 10 : 15
    rightPadding: leftPadding
    topPadding: 4
    bottomPadding: 4
    hoverEnabled: true
    opacity: enabled ? 1 : 0.42
    font.pixelSize: compact ? 12 : 13
    font.weight: primary ? Font.DemiBold : Font.Medium
    contentItem: Text {
        id: label
        font: button.font
        text: button.text
        textFormat: Text.PlainText
        color: button.primary ? Theme.darkText
             : button.danger ? Theme.red
             : button.checked ? Theme.accent : Theme.text
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: 7
        color: {
            if (button.primary)
                return button.down ? "#2aba9e" : button.hovered ? "#70efcf" : Theme.accent
            if (button.checked)
                return Theme.accentDark
            if (button.down)
                return Theme.line
            if (button.hovered)
                return button.danger ? "#432531" : Theme.hover
            return button.flat ? "transparent" : Theme.raised
        }
        border.color: button.visualFocus || button.checked ? Theme.accent
                      : button.primary || button.flat ? "transparent" : Theme.line
    }
    ToolTip.visible: hovered && hint.length > 0
    ToolTip.delay: 500
    ToolTip.text: hint
}
