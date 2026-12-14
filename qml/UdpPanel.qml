import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SkyWalker.Diag

Dialog {
    id: panel
    title: "本机 UDP JSON 曲线"
    modal: true
    standardButtons: Dialog.Close
    onClosed: receiver.stop()
    UdpScope { id: receiver }
    contentItem: ColumnLayout {
        RowLayout {
            Layout.fillWidth: true
            Field {
                id: port
                text: "9870"
                validator: IntValidator { bottom: 1024; top: 65535 }
                inputMethodHints: Qt.ImhDigitsOnly
                enabled: !receiver.listening
                Accessible.name: "UDP 端口"
            }
            ActionButton {
                text: receiver.listening ? "停止" : "监听"
                enabled: receiver.listening || port.acceptableInput
                onClicked: receiver.listening ? receiver.stop() : receiver.start(Number(port.text))
            }
        }
        Label {
            Layout.fillWidth: true
            text: receiver.status || "仅监听本机。每个 UDP 包包含一个 JSON 对象。"
            color: Theme.muted
            wrapMode: Text.Wrap
        }
        TraceView {
            Layout.fillHeight: true
            Layout.fillWidth: true
            replay: true
            catalog: receiver.catalog
        }
    }
}
