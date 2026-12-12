pragma Singleton
import QtQuick

QtObject {
    readonly property bool mobile: Qt.platform.os === "android" || Qt.platform.os === "ios"
    readonly property color base: "#0a121d"
    readonly property color rail: "#0e1926"
    readonly property color panel: "#111e2d"
    readonly property color raised: "#18293a"
    readonly property color field: "#0a1521"
    readonly property color line: "#273a4c"
    readonly property color hover: "#21374a"
    readonly property color text: "#edf4fc"
    readonly property color muted: "#a2b6ca"
    readonly property color subtle: "#849ab0"
    readonly property color accent: "#45dfbf"
    readonly property color accentDark: "#103932"
    readonly property color darkText: "#042923"
    readonly property color blue: "#73b4ff"
    readonly property color amber: "#ffc16b"
    readonly property color red: "#ff8390"
    readonly property string mono: Qt.platform.os === "windows" ? "Consolas"
                                  : (Qt.platform.os === "osx" || Qt.platform.os === "ios") ? "Menlo" : "Monospace"
    readonly property var windows: [2, 5, 10, 20, 30, 60]
    readonly property var swatches: [
        "#40debf", "#67aaff", "#ffb35b", "#c99dff", "#ff788e", "#e1da68", "#67d5ff", "#a3e17c",
        "#ff99cb", "#6d8cff", "#f48e53", "#b7ccdc", "#80f1f6", "#ee83ff", "#c7f185", "#ffd3a0"
    ]

    function pad(n, length) {
        return Math.floor(n).toString().padStart(length, "0")
    }

    function clock(milliseconds, fractions) {
        const ms = Math.max(0, Math.floor(milliseconds || 0))
        const h = Math.floor(ms / 3600000)
        const m = Math.floor(ms / 60000) % 60
        const s = Math.floor(ms / 1000) % 60
        return (h > 0 ? pad(h, 2) + ":" : "") + pad(m, 2) + ":" + pad(s, 2)
                + (fractions ? "." + pad(ms % 1000, 3) : "")
    }

    function bytes(n) {
        if (n >= 1073741824)
            return (n / 1073741824).toFixed(2) + " GiB"
        if (n >= 1048576)
            return (n / 1048576).toFixed(2) + " MiB"
        if (n >= 1024)
            return (n / 1024).toFixed(1) + " KiB"
        return Math.floor(n) + " B"
    }

    function display(value) {
        return value === undefined || value === null || value === "" ? "—" : String(value)
    }
}
