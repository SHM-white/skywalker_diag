import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQml.Models
import SkyWalker.Diag

Item {
    id: page
    readonly property bool singlePane: width < 790 || height < 420
    property bool choosing: false

    readonly property Item focusItem: Window.activeFocusItem
    readonly property bool shortcutsEnabled: visible && enabled && Backend.online
                                             && !(focusItem instanceof TextInput)
                                             && !(focusItem instanceof TextEdit)

    // Look only for existing controls in the two panes, skipping data delegates.
    function findControl(root, matches) {
        if (!root || root instanceof ListView || root instanceof TableView)
            return null
        if (matches(root))
            return root
        for (const child of root.children) {
            const found = findControl(child, matches)
            if (found)
                return found
        }
        return null
    }

    readonly property Item pauseButton: findControl(plot, item =>
        typeof item.clicked === "function"
        && /^(暂停|冻结|继续|恢复|解冻)(实时|绘图|更新|刷新)?$|^(pause|resume|freeze|unfreeze)$/i.test(item.text))
    readonly property TextField searchField: findControl(channels, item =>
        item instanceof TextField && /搜索|筛选|过滤|查找|名称|关键字|关键词|search|filter/i.test(item.placeholderText))

    function resetView() {
        Backend.setSeconds(Backend.view.defaultSeconds ?? 10)
    }

    DelegateModel {
        id: channelRows
        model: Backend.catalog
        delegate: Item {}
    }
    TextEdit {
        id: csvClipboard
        visible: false
        textFormat: TextEdit.PlainText
    }
    Timer { id: snapshotFeedback; interval: 1600 }

    function csvField(value) {
        return '"' + String(value).replace(/"/g, '""') + '"'
    }

    function plottedChannelName(row) {
        const plotted = row.plotted ?? row.inPlot ?? row.selected ?? row.checked
                        ?? row.active ?? row.visible ?? row.enabled
        if (!plotted)
            return null
        return row.name ?? row.keyName ?? row.displayName ?? row.label ?? row.display
    }

    function snapshotRow(index) {
        const row = channelRows.items.get(index).model
        const name = plottedChannelName(row)
        if (name == null)
            return null
        const value = row.latestValue ?? row.latest ?? row.lastValue ?? row.value
                      ?? row.valueText ?? row.latestText ?? row.lastText
        return value != null ? { name: name, value: value } : null
    }

    function hasSnapshotData() {
        for (let i = 0; i < channelRows.items.count; ++i) {
            if (snapshotRow(i))
                return true
        }
        return false
    }

    function copyText(text) {
        csvClipboard.text = text
        csvClipboard.selectAll()
        csvClipboard.copy()
        csvClipboard.clear()
    }

    function copySnapshot() {
        const lines = ["channel,value"]
        for (let i = 0; i < channelRows.items.count; ++i) {
            const row = snapshotRow(i)
            if (row)
                lines.push(csvField(row.name) + "," + csvField(row.value))
        }
        if (lines.length > 1)
            copyText(lines.join("\r\n"))
        snapshotStatus.text = lines.length > 1 ? "已复制 " + (lines.length - 1) + " 项" : "暂无快照"
        snapshotFeedback.restart()
    }

    function copyChannelNames() {
        const names = []
        for (let i = 0; i < channelRows.items.count; ++i) {
            const name = plottedChannelName(channelRows.items.get(i).model)
            if (name != null)
                names.push(name)
        }
        if (names.length > 0)
            copyText(names.join("\n"))
        snapshotStatus.text = names.length > 0 ? "已复制 " + names.length + " 个通道名" : "暂无绘图通道"
        snapshotFeedback.restart()
    }

    Shortcut {
        sequence: "R"
        autoRepeat: false
        enabled: page.shortcutsEnabled && plot.visible
        onActivated: page.resetView()
    }
    Shortcut {
        sequence: "Ctrl+E"
        autoRepeat: false
        enabled: page.shortcutsEnabled && plot.visible && page.hasSnapshotData()
        onActivated: page.copySnapshot()
    }
    Shortcut {
        sequence: "Space"
        autoRepeat: false
        enabled: page.shortcutsEnabled && page.pauseButton !== null
                 && page.pauseButton.visible && page.pauseButton.enabled
        onActivated: {
            const button = page.pauseButton
            if (typeof button.click === "function") {
                button.click()
            } else {
                if (button instanceof AbstractButton && button.checkable)
                    button.toggle()
                button.clicked()
            }
        }
    }
    Shortcut {
        sequence: "Ctrl+F"
        autoRepeat: false
        enabled: page.shortcutsEnabled && page.searchField !== null
                 && page.searchField.enabled && !page.searchField.readOnly
                 && (!channels.visible || page.searchField.visible)
        onActivated: {
            if (page.singlePane)
                page.choosing = true
            else if (!channels.visible)
                Backend.showCatalog(true)
            if (page.searchField.visible)
                page.searchField.forceActiveFocus(Qt.ShortcutFocusReason)
        }
    }
    Shortcut {
        sequence: "Escape"
        autoRepeat: false
        enabled: page.visible && page.searchField !== null && page.searchField.activeFocus
                 && page.searchField.length > 0 && !page.searchField.readOnly
        onActivated: {
            page.searchField.clear()
            page.searchField.textEdited()
        }
    }

    ToolButton {
        id: clearSearch
        parent: page.searchField || page
        anchors.right: parent.right
        anchors.rightMargin: 2
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(26, parent.height)
        height: width
        visible: page.searchField !== null && page.searchField.length > 0 && !page.searchField.readOnly
                 && !page.findControl(page.searchField.parent, item =>
                     item !== clearSearch && typeof item.clicked === "function"
                     && /^(×|清空|清除|clear)(搜索|筛选|过滤)?$/i.test(item.text))
        focusPolicy: Qt.NoFocus
        text: "×"
        palette.buttonText: Theme.accent
        Accessible.name: "清空搜索"
        ToolTip.visible: hovered
        ToolTip.text: Accessible.name
        onClicked: {
            page.searchField.clear()
            page.searchField.textEdited()
            page.searchField.forceActiveFocus(Qt.MouseFocusReason)
        }
    }
    Binding {
        target: page.searchField
        property: "rightPadding"
        when: clearSearch.visible
        value: clearSearch.width + 4
    }

    component ShortcutTip: ToolTip {
        id: tip
        required property Item control
        parent: control
        visible: control !== null && control.visible && control.enabled && !!control.hovered
        delay: 500
        background: Rectangle {
            radius: 4
            color: tip.palette.toolTipBase
            border.color: Theme.line
        }
    }
    ShortcutTip {
        control: page.pauseButton
        text: "暂停或继续绘图（Space）"
    }
    ShortcutTip {
        control: page.searchField
        text: "搜索信号（Ctrl+F，Esc 清空）"
    }

    Panel {
        anchors.fill: parent
        visible: !Backend.online
        EmptyState {
            anchors.fill: parent
            heading: Backend.connectedOrTrying ? "等待设备目录" : "先连接设备"
            detail: Backend.connectedOrTrying ? Backend.detail
                    : !Backend.serialAvailable ? "连接内置模拟设备即可查看 16 路变量。" : "可使用内置模拟设备查看 16 路变量，也可以连接桌面串口。"
            actionText: "前往设备连接"
            onActivated: Backend.setPage(0)
        }
    }
    RowLayout {
        anchors.fill: parent
        spacing: 0
        visible: Backend.online
        ChannelTable {
            id: channels
            Layout.fillHeight: true
            Layout.fillWidth: page.singlePane
            Layout.preferredWidth: page.singlePane ? 1 : Math.min(Backend.view.catalogWidth, Math.max(360, page.width - 410))
            Layout.minimumWidth: page.singlePane ? 0 : 360
            visible: page.singlePane ? page.choosing : Backend.view.catalogVisible
            singlePane: page.singlePane
            onShowPlot: page.choosing = false
        }
        Item {
            Layout.fillHeight: true
            Layout.preferredWidth: 14
            visible: !page.singlePane && Backend.view.catalogVisible
            Rectangle {
                anchors.centerIn: parent
                width: 3
                radius: 2
                height: 46
                color: resize.containsMouse || resize.pressed ? Theme.accent : Theme.line
            }
            MouseArea {
                id: resize
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.SplitHCursor
                property real startX: 0
                property int startWidth: 0
                onPressed: function(mouse) {
                    startX = mapToItem(page, mouse.x, mouse.y).x
                    startWidth = channels.width
                }
                onPositionChanged: function(mouse) {
                    if (pressed) {
                        const delta = mapToItem(page, mouse.x, mouse.y).x - startX
                        Backend.setCatalogWidth(Math.round(Math.min(page.width - 410, startWidth + delta)))
                    }
                }
                onDoubleClicked: Backend.setCatalogWidth(460)
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: page.singlePane ? 0 : 380
            visible: !page.singlePane || !page.choosing
            RowLayout {
                Layout.fillWidth: true
                Label {
                    id: snapshotStatus
                    Layout.fillWidth: true
                    color: Theme.subtle
                    elide: Text.ElideRight
                    opacity: snapshotFeedback.running ? 1 : 0
                }
                ActionButton {
                    compact: true
                    text: "重置视图"
                    hint: "重置绘图时间窗口（R）"
                    onClicked: page.resetView()
                }
                ActionButton {
                    compact: true
                    text: "复制快照"
                    hint: "复制当前绘图通道名称和最新值为 CSV（Ctrl+E）"
                    onClicked: page.copySnapshot()
                }
                ActionButton {
                    compact: true
                    text: "复制列表"
                    hint: "复制当前绘图通道名，每行一个"
                    onClicked: page.copyChannelNames()
                }
            }
            TraceView {
                id: plot
                Layout.fillWidth: true
                Layout.fillHeight: true
                singlePane: page.singlePane
                onShowChannels: page.choosing = true
                catalog: Backend.catalog
            }
        }
    }
}
