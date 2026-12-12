import QtQuick
import QtQuick.Controls
import SkyWalker.Diag

ComboBox {
    id: control
    implicitHeight: Theme.mobile ? 44 : 36
    implicitWidth: 142
    font.pixelSize: 13
    leftPadding: 11
    rightPadding: 28
    hoverEnabled: true
    opacity: enabled ? 1 : 0.5
    contentItem: Text {
        text: control.displayText
        font: control.font
        textFormat: Text.PlainText
        color: Theme.text
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Item {
        x: control.width - 23
        y: (control.height - height) / 2
        width: 12
        height: 8
        Rectangle { x: 0; y: 3; width: 7; height: 1.6; rotation: 42; color: Theme.muted }
        Rectangle { x: 5; y: 3; width: 7; height: 1.6; rotation: -42; color: Theme.muted }
    }
    background: Rectangle {
        radius: 6
        color: control.hovered ? Theme.raised : Theme.field
        border.color: control.visualFocus || control.down ? Theme.accent : Theme.line
    }
    delegate: ItemDelegate {
        id: option
        required property int index
        width: control.width
        height: Theme.mobile ? 44 : 34
        highlighted: control.highlightedIndex === index
        contentItem: Text {
            text: control.textAt(option.index)
            textFormat: Text.PlainText
            verticalAlignment: Text.AlignVCenter
            color: option.index === control.currentIndex ? Theme.accent : Theme.text
            elide: Text.ElideRight
            font: control.font
        }
        background: Rectangle {
            color: option.highlighted ? Theme.hover : Theme.raised
        }
    }
}
