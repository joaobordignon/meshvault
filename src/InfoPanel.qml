// InfoPanel.qml — bottom info bar and collapsible details drawer under the 3D viewport.
// Shows dimensions, triangle count, volume, clickable #tags with overflow "+N" badge so
// nothing clips at ~500–600 px viewport width, and a fixed-width right action group
// (Rename [phase 2 disabled], Favorite ★, Trash [phase 2 disabled], Details toggle).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import MeshVault

Rectangle {
    id: root
    property string source: ""
    property var mesh: null        // the viewer's MeshGeometry
    property bool expanded: false

    signal tagClicked(string tag)
    signal toastRequested(string message)

    color: "#141417"
    implicitHeight: mainColumn.implicitHeight

    // Bumped whenever the library changes, so `entry` re-reads favorites,
    // categories and rescans.
    property int revision: 0
    Connections {
        target: library
        function onDataChanged() { root.revision++ }
        function onModelReset() { root.revision++ }
        function onCountChanged() { root.revision++ }
    }

    readonly property var entry: {
        root.revision
        if (!root.source)
            return null
        const map = library.entry(root.source)
        if (map && map.path)
            return map
        const row = library.indexOf(root.source)
        return row >= 0 ? library.get(row) : null
    }
    readonly property bool hasEntry: entry !== null && entry.path !== undefined && entry.path !== ""
    readonly property bool ready: mesh && mesh.status === MeshGeometry.Ready

    readonly property var allTags: hasEntry && entry.tags ? entry.tags : []
    readonly property var allHealth: hasEntry && entry.health ? entry.health : []

    // Calculate how many tags fit cleanly into tagsContainer.width without clipping,
    // reserving space for a "+N" badge when not all tags fit.
    readonly property int fittingTagCount: {
        const avail = Math.max(0, tagsContainer.width - (healthBadge.visible ? healthBadge.width + 6 : 0))
        const list = root.allTags
        if (!list || list.length === 0 || avail < 36)
            return 0
        var used = 0
        var count = 0
        for (var i = 0; i < list.length; ++i) {
            const labelLen = Math.min(String(list[i]).length, 16)
            const estWidth = labelLen * 6.8 + 18
            const remainingAfter = list.length - (i + 1)
            const reserveOverflow = remainingAfter > 0 ? 32 : 0
            if (used + estWidth + reserveOverflow <= avail) {
                used += estWidth + 4
                count++
            } else {
                break
            }
        }
        return count
    }

    readonly property var visibleTags: allTags.slice(0, fittingTagCount)
    readonly property int hiddenTagCount: Math.max(0, allTags.length - fittingTagCount)

    function number(v, decimals) {
        translator.language
        return Number(v).toLocaleString(Qt.locale(), 'f', decimals)
    }
    function fileSize(bytes) {
        translator.language
        if (!bytes || bytes <= 0) return "–"
        if (bytes >= 1048576) return qsTr("%1 MB").arg(number(bytes / 1048576, 1))
        return qsTr("%1 KB").arg(number(Math.max(bytes / 1024, 0.1), 1))
    }
    function baseName(path) {
        if (!path) return ""
        return path.substring(path.lastIndexOf("/") + 1)
    }

    ColumnLayout {
        id: mainColumn
        width: parent.width
        spacing: 0

        // Top hairline border
        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#26262c"
        }

        // --- Compact info bar (always visible) ---
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 8
            Layout.topMargin: 5
            Layout.bottomMargin: 5
            spacing: 8

            // Dimensions · Triangles (· Volume when wide enough)
            Text {
                id: statsText
                font.pixelSize: 12
                color: "#dcdce2"
                elide: Text.ElideRight
                text: {
                    translator.language
                    if (!root.source)
                        return qsTr("No file selected")
                    var parts = []
                    if (root.ready) {
                        const s = root.mesh.size
                        parts.push(qsTr("%1 × %2 × %3 mm")
                                   .arg(root.number(s.x, 0))
                                   .arg(root.number(s.y, 0))
                                   .arg(root.number(s.z, 0)))
                        parts.push(root.number(root.mesh.triangles, 0) + " △")
                        if (root.mesh.volume > 0 && root.width >= 620)
                            parts.push(qsTr("%1 cm³").arg(root.number(root.mesh.volume / 1000, 1)))
                    } else if (root.hasEntry && root.entry.triangles >= 0) {
                        parts.push(root.number(root.entry.triangles, 0) + " △")
                    } else {
                        parts.push(root.baseName(root.source))
                    }
                    return parts.join(" · ")
                }
            }

            // Remaining middle width: unclipped tags + "+N" overflow badge + health badge
            Item {
                id: tagsContainer
                Layout.fillWidth: true
                Layout.minimumWidth: 40
                height: 22

                Row {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    Repeater {
                        model: root.visibleTags
                        delegate: Rectangle {
                            height: 20
                            width: Math.min(124, tagText.implicitWidth + 10)
                            radius: Math.min(3, theme.radius)
                            color: tagMouse.containsMouse ? "#282832" : "#1c1c22"
                            border.color: tagMouse.containsMouse ? theme.accent : "#26262c"
                            border.width: 1

                            Text {
                                id: tagText
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.leftMargin: 5
                                anchors.rightMargin: 5
                                anchors.verticalCenter: parent.verticalCenter
                                text: "#" + modelData
                                font.pixelSize: 11
                                color: tagMouse.containsMouse ? theme.accent : "#8a8a94"
                                elide: Text.ElideRight
                            }

                            MouseArea {
                                id: tagMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.tagClicked(modelData)
                            }
                        }
                    }

                    // Overflow "+N" tag counter pill (click opens Details drawer)
                    Rectangle {
                        visible: root.hiddenTagCount > 0
                        height: 20
                        width: overflowText.implicitWidth + 10
                        radius: Math.min(3, theme.radius)
                        color: overflowMouse.containsMouse ? "#282832" : "#1c1c22"
                        border.color: "#26262c"
                        border.width: 1

                        Text {
                            id: overflowText
                            anchors.centerIn: parent
                            text: "+" + root.hiddenTagCount
                            font.pixelSize: 11
                            color: "#8a8a94"
                        }

                        MouseArea {
                            id: overflowMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.expanded = true
                            ToolTip.visible: containsMouse
                            ToolTip.text: root.allTags.slice(root.fittingTagCount).map(function(t) { return "#" + t }).join("  ")
                        }
                    }

                    // Compact health warning pill
                    Rectangle {
                        id: healthBadge
                        visible: root.allHealth.length > 0
                        height: 20
                        width: healthText.implicitWidth + 10
                        radius: Math.min(3, theme.radius)
                        color: "#291c14"
                        border.color: "#f59e0b"
                        border.width: 1

                        Text {
                            id: healthText
                            anchors.centerIn: parent
                            text: "⚠ " + (root.allHealth.length === 1 ? root.allHealth[0] : root.allHealth.length)
                            font.pixelSize: 11
                            color: "#f59e0b"
                        }
                    }
                }
            }

            // Fixed-width right-side action group: Rename · ★ · 🗑 · Details
            RowLayout {
                Layout.fillWidth: false
                spacing: 2

                ToolButton {
                    flat: true
                    enabled: false
                    implicitHeight: 24
                    text: qsTr("Rename")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Coming in the next update")
                    contentItem: Text {
                        leftPadding: 4; rightPadding: 4
                        text: "✎ " + parent.text
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 11
                        color: "#55555c"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: "transparent"
                    }
                }

                ToolButton {
                    flat: true
                    enabled: root.source !== ""
                    implicitWidth: 26
                    implicitHeight: 24
                    ToolTip.visible: hovered
                    ToolTip.text: (root.hasEntry && root.entry.favorite ? qsTr("Remove from favorites") : qsTr("Add to favorites")) + " (F)"
                    onClicked: if (root.source !== "") library.toggleFavorite(root.source)
                    contentItem: Text {
                        text: root.hasEntry && root.entry.favorite ? "★" : "☆"
                        font.pixelSize: 14
                        color: root.hasEntry && root.entry.favorite ? theme.accent : (parent.hovered ? "#dcdce2" : "#8a8a94")
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: parent.hovered ? "#22222a" : "transparent"
                    }
                }

                ToolButton {
                    flat: true
                    enabled: false
                    implicitWidth: 26
                    implicitHeight: 24
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Coming in the next update")
                    contentItem: Text {
                        text: "🗑"
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 12
                        color: "#55555c"
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: "transparent"
                    }
                }

                ToolButton {
                    flat: true
                    implicitHeight: 24
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Toggle details") + " (I)"
                    onClicked: root.expanded = !root.expanded
                    contentItem: Text {
                        leftPadding: 4; rightPadding: 4
                        text: (root.expanded ? "▾ " : "▸ ") + qsTr("Details")
                        font.pixelSize: 11
                        color: root.expanded ? theme.accent : (parent.hovered ? "#dcdce2" : "#8a8a94")
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: parent.hovered ? "#22222a" : "transparent"
                    }
                }
            }
        }

        // --- Collapsible Details Drawer (toggled with I) ---
        Rectangle {
            Layout.fillWidth: true
            visible: root.expanded && root.source !== ""
            implicitHeight: detailsCol.implicitHeight + 20
            color: "#111114"

            Rectangle {
                anchors.top: parent.top
                width: parent.width
                height: 1
                color: "#26262c"
            }

            ColumnLayout {
                id: detailsCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 12
                spacing: 8

                GridLayout {
                    Layout.fillWidth: true
                    columns: 6
                    columnSpacing: 14
                    rowSpacing: 6

                    Label { text: qsTr("Path"); color: "#8a8a94"; font.pixelSize: 11 }
                    Label {
                        Layout.columnSpan: 5
                        Layout.fillWidth: true
                        text: root.source
                        color: "#dcdce2"
                        font.pixelSize: 11
                        elide: Text.ElideMiddle
                    }

                    Label { text: qsTr("Size"); color: "#8a8a94"; font.pixelSize: 11 }
                    Label {
                        text: root.hasEntry ? root.fileSize(root.entry.size) : "–"
                        color: "#dcdce2"
                        font.pixelSize: 11
                    }

                    Label { text: qsTr("Volume"); color: "#8a8a94"; font.pixelSize: 11 }
                    Label {
                        text: root.ready && root.mesh.volume > 0 ? qsTr("%1 cm³").arg(root.number(root.mesh.volume / 1000, 2)) : "–"
                        color: "#dcdce2"
                        font.pixelSize: 11
                    }

                    Label { text: qsTr("Manifold"); color: "#8a8a94"; font.pixelSize: 11 }
                    Label {
                        text: !root.ready ? "–" : (root.mesh.manifold ? qsTr("Yes") : qsTr("No"))
                        color: root.ready && !root.mesh.manifold ? "#f59e0b" : "#dcdce2"
                        font.pixelSize: 11
                    }

                    Label { text: qsTr("Category"); color: "#8a8a94"; font.pixelSize: 11 }
                    Label {
                        Layout.columnSpan: 5
                        Layout.fillWidth: true
                        text: root.hasEntry && root.entry.category ? root.entry.category : "–"
                        color: "#dcdce2"
                        font.pixelSize: 11
                    }

                    Label {
                        visible: root.hasEntry && root.entry.duplicateOf !== ""
                        text: qsTr("Duplicate of")
                        color: "#8a8a94"
                        font.pixelSize: 11
                    }
                    Label {
                        visible: root.hasEntry && root.entry.duplicateOf !== ""
                        Layout.columnSpan: 5
                        Layout.fillWidth: true
                        text: root.hasEntry ? root.entry.duplicateOf : ""
                        color: "#f59e0b"
                        font.pixelSize: 11
                        elide: Text.ElideMiddle
                    }
                }

                // Full wrapped tag list in details drawer when tags exist
                Flow {
                    Layout.fillWidth: true
                    spacing: 4
                    visible: root.allTags.length > 0

                    Repeater {
                        model: root.allTags
                        delegate: Rectangle {
                            height: 20
                            width: fullTagLabel.implicitWidth + 10
                            radius: Math.min(3, theme.radius)
                            color: fullTagMouse.containsMouse ? "#282832" : "#1c1c22"
                            border.color: fullTagMouse.containsMouse ? theme.accent : "#26262c"
                            border.width: 1

                            Text {
                                id: fullTagLabel
                                anchors.centerIn: parent
                                text: "#" + modelData
                                font.pixelSize: 11
                                color: fullTagMouse.containsMouse ? theme.accent : "#8a8a94"
                            }

                            MouseArea {
                                id: fullTagMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.tagClicked(modelData)
                            }
                        }
                    }
                }
            }
        }
    }
}
