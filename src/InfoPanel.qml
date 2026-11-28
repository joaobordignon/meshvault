// InfoPanel.qml — bottom info bar and collapsible details drawer under the 3D viewport.
// Shows dimensions, triangle count, volume, clickable #tags with overflow "+N" badge
// (shown only after at least one visible tag), clipped middle container so tags/health
// never overlap the right-hand action group:
//   [Export to STL ▾] (for 3MF) · [✎ Rename] (F2) · [★] (F) · [🗑] (Delete) · [▸ Details] (I)
// Rename, Trash, and Export to STL are disabled when !vault.canModify(source) or vault.busy,
// with a tooltip explaining why when outside the managed library folder.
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
    signal renameRequested(string path)
    signal trashRequested(string path)
    signal exportStlRequested(string path, bool trashSource)
    signal tagWithAiRequested(string path)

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
    readonly property bool is3mf: root.source.toLowerCase().endsWith(".3mf")
    readonly property bool canModifyFile: {
        root.revision
        return root.source !== "" && vault.canModify(root.source)
    }

    readonly property var allTags: hasEntry && entry.tags ? entry.tags : []
    readonly property var allHealth: hasEntry && entry.health ? entry.health : []

    // Calculate how many tags fit cleanly into tagsContainer.width alongside the health pill.
    // Always allow at least 1 visible tag when space permits (> 44 px), and only show "+N"
    // after at least one tag is visible.
    readonly property int fittingTagCount: {
        const list = root.allTags
        if (!list || list.length === 0)
            return 0
        const healthReserve = healthBadge.visible ? (healthBadge.width + 6) : 0
        const avail = Math.max(0, tagsContainer.width - healthReserve)
        if (avail < 44)
            return 0

        var used = 0
        var count = 0
        for (var i = 0; i < list.length; ++i) {
            const labelLen = Math.min(String(list[i]).length, 14)
            const estWidth = Math.min(110, labelLen * 6.5 + 16)
            const remainingAfter = list.length - (i + 1)
            const reserveOverflow = remainingAfter > 0 ? 30 : 0
            if (used + estWidth + reserveOverflow <= avail) {
                used += estWidth + 4
                count++
            } else if (count === 0 && avail >= 52) {
                // Ensure the first tag is shown (elided to fit) rather than a bare "+1".
                count = 1
                break
            } else {
                break
            }
        }
        return count
    }

    readonly property var visibleTags: allTags.slice(0, fittingTagCount)
    readonly property int hiddenTagCount: fittingTagCount > 0 ? Math.max(0, allTags.length - fittingTagCount) : 0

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
                        if (root.mesh.volume > 0 && root.width >= 660)
                            parts.push(qsTr("%1 cm³").arg(root.number(root.mesh.volume / 1000, 1)))
                    } else if (root.hasEntry && root.entry.triangles >= 0) {
                        parts.push(root.number(root.entry.triangles, 0) + " △")
                    } else {
                        parts.push(root.baseName(root.source))
                    }
                    return parts.join(" · ")
                }
            }

            // Clipped middle area: visible tags + "+N" overflow badge + health badge
            Item {
                id: tagsContainer
                Layout.fillWidth: true
                Layout.minimumWidth: 20
                height: 22
                clip: true

                Row {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    Repeater {
                        model: root.visibleTags
                        delegate: Rectangle {
                            readonly property real maxFirstTagW: Math.max(44, tagsContainer.width - (healthBadge.visible ? healthBadge.width + 6 : 0) - (root.hiddenTagCount > 0 ? 32 : 0))
                            height: 20
                            width: Math.min(110, maxFirstTagW, tagText.implicitWidth + 10)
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

                    // Overflow "+N" tag counter pill (only shown when at least 1 tag is visible)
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
                        width: Math.min(148, healthText.implicitWidth + 10)
                        radius: Math.min(3, theme.radius)
                        color: "#291c14"
                        border.color: "#f59e0b"
                        border.width: 1

                        Text {
                            id: healthText
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: 5
                            anchors.rightMargin: 5
                            anchors.verticalCenter: parent.verticalCenter
                            text: "⚠ " + (root.allHealth.length === 1 && root.width >= 580 ? root.allHealth[0] : root.allHealth.length)
                            font.pixelSize: 11
                            color: "#f59e0b"
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            // Fixed-width right-side action group: [✦ Tag with AI] · [Export to STL ▾] · [✎ Rename] · [★] · [🗑] · [▸ Details]
            RowLayout {
                Layout.fillWidth: false
                Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                spacing: 2

                // Tag with AI (visible when tagger.hasKey)
                ToolButton {
                    visible: tagger.hasKey && root.source !== ""
                    flat: true
                    enabled: !tagger.running && !vault.busy
                    implicitHeight: 24
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Tag with AI")
                    onClicked: root.tagWithAiRequested(root.source)
                    contentItem: Text {
                        leftPadding: 4; rightPadding: 4
                        text: "✦ " + qsTr("Tag with AI")
                        font.pixelSize: 11
                        color: parent.enabled ? (parent.hovered ? theme.accent : "#dcdce2") : "#55555c"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: parent.hovered ? "#22222a" : "transparent"
                    }
                }

                // Export to STL dropdown (only visible for .3mf files)
                Item {
                    visible: root.is3mf
                    implicitWidth: exportBtnText.implicitWidth + 12
                    implicitHeight: 24

                    Rectangle {
                        anchors.fill: parent
                        radius: Math.min(3, theme.radius)
                        color: (root.canModifyFile && !vault.busy && exportHover.hovered) || exportStlPopup.opened ? "#22222a" : "transparent"
                    }

                    Text {
                        id: exportBtnText
                        anchors.centerIn: parent
                        text: qsTr("Export to STL") + " ▾"
                        font.pixelSize: 11
                        color: (root.canModifyFile && !vault.busy)
                            ? (exportHover.hovered || exportStlPopup.opened ? "#ffffff" : "#dcdce2")
                            : "#55555c"
                    }

                    HoverHandler { id: exportHover }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (root.canModifyFile && !vault.busy) {
                                if (exportStlPopup.opened)
                                    exportStlPopup.close()
                                else
                                    exportStlPopup.open()
                            }
                        }
                    }

                    ToolTip.visible: exportHover.hovered
                    ToolTip.text: !root.canModifyFile
                        ? qsTr("Outside your library folder — MeshVault only indexes it")
                        : qsTr("Export to STL")

                    Popup {
                        id: exportStlPopup
                        x: Math.min(0, parent.width - width)
                        y: -implicitHeight - 4
                        width: 224
                        padding: 4
                        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

                        background: Rectangle {
                            color: "#1b1b20"
                            border.color: "#2c2c34"
                            border.width: 1
                            radius: Math.min(6, theme.radius)

                            Rectangle {
                                z: -1
                                anchors.fill: parent
                                anchors.topMargin: 2
                                anchors.bottomMargin: -3
                                anchors.leftMargin: -1
                                anchors.rightMargin: -1
                                radius: parent.radius + 1
                                color: "#66000000"
                            }
                        }

                        contentItem: ColumnLayout {
                            spacing: 2

                            Repeater {
                                model: [
                                    { label: qsTr("Export STL beside it"), trashSource: false },
                                    { label: qsTr("Export STL and trash the 3MF"), trashSource: true }
                                ]
                                delegate: Rectangle {
                                    Layout.fillWidth: true
                                    height: 30
                                    radius: Math.min(4, theme.radius)
                                    color: expRowMouse.containsMouse ? "#282832" : "transparent"

                                    Text {
                                        anchors.fill: parent
                                        anchors.leftMargin: 10
                                        anchors.rightMargin: 10
                                        verticalAlignment: Text.AlignVCenter
                                        text: modelData.label
                                        font.pixelSize: 12
                                        color: expRowMouse.containsMouse ? "#ffffff" : "#dcdce2"
                                        elide: Text.ElideRight
                                    }

                                    MouseArea {
                                        id: expRowMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        onClicked: {
                                            exportStlPopup.close()
                                            root.exportStlRequested(root.source, modelData.trashSource)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Rename (F2) — wrapper Item keeps HoverHandler active even when disabled
                Item {
                    implicitWidth: renameBtnText.implicitWidth + 10
                    implicitHeight: 24

                    Rectangle {
                        anchors.fill: parent
                        radius: Math.min(3, theme.radius)
                        color: (root.canModifyFile && !vault.busy && renameHover.hovered) ? "#22222a" : "transparent"
                    }

                    Text {
                        id: renameBtnText
                        anchors.centerIn: parent
                        text: "✎ " + qsTr("Rename")
                        font.pixelSize: 11
                        color: (root.canModifyFile && !vault.busy)
                            ? (renameHover.hovered ? "#ffffff" : "#dcdce2")
                            : "#55555c"
                    }

                    HoverHandler { id: renameHover }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (root.canModifyFile && !vault.busy && root.source !== "")
                                root.renameRequested(root.source)
                        }
                    }

                    ToolTip.visible: renameHover.hovered && root.source !== ""
                    ToolTip.text: !root.canModifyFile
                        ? qsTr("Outside your library folder — MeshVault only indexes it")
                        : (qsTr("Rename") + " (F2)")
                }

                // Favorite (F)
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

                // Trash (Delete) — wrapper Item keeps HoverHandler active even when disabled
                Item {
                    implicitWidth: 26
                    implicitHeight: 24

                    Rectangle {
                        anchors.fill: parent
                        radius: Math.min(3, theme.radius)
                        color: (root.canModifyFile && !vault.busy && trashHover.hovered) ? "#22222a" : "transparent"
                    }

                    Text {
                        anchors.centerIn: parent
                        text: "🗑"
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 12
                        color: (root.canModifyFile && !vault.busy)
                            ? (trashHover.hovered ? "#ef4444" : "#8a8a94")
                            : "#55555c"
                    }

                    HoverHandler { id: trashHover }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (root.canModifyFile && !vault.busy && root.source !== "")
                                root.trashRequested(root.source)
                        }
                    }

                    ToolTip.visible: trashHover.hovered && root.source !== ""
                    ToolTip.text: !root.canModifyFile
                        ? qsTr("Outside your library folder — MeshVault only indexes it")
                        : (qsTr("Move to trash") + " (Del)")
                }

                // Details toggle (I)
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
