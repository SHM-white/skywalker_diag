import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

Item {
    id: blank
    property string heading: ""
    property string detail: ""
    property string actionText: ""
    signal activated()
    implicitHeight: body.implicitHeight + 32

    ColumnLayout {
        id: body
        anchors.centerIn: parent
        width: Math.max(0, Math.min(400, parent.width - 32))
        spacing: 11
        Row {
            visible: blank.height > 175
            Layout.alignment: Qt.AlignHCenter
            spacing: 4
            height: 32
            Repeater {
                model: [7, 13, 25, 31, 17, 9, 15, 7]
                delegate: Rectangle {
                    required property int modelData
                    width: 4
                    height: modelData
                    radius: 2
                    y: (32 - height) / 2
                    color: Theme.accent
                    opacity: 0.35 + modelData / 50
                }
            }
        }
        Label {
            Layout.fillWidth: true
            text: blank.heading
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: 17
            font.weight: Font.DemiBold
            color: Theme.text
        }
        Label {
            Layout.fillWidth: true
            text: blank.detail
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: 13
            color: Theme.muted
        }
        ActionButton {
            visible: blank.actionText.length > 0
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 6
            primary: true
            text: blank.actionText
            onClicked: blank.activated()
        }
    }
}
