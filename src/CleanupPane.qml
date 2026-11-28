// CleanupPane.qml — Phase 2 Cleanup review screen.
// Replaces the grid + viewer area when sidebar "Cleanup" is active.
// Header: "Clean up your library" + [Scan for changes] (vault.buildPlan; spinner while vault.planning)
//         + [Apply N changes] (opens confirm popup -> vault.applyPlan).
// Body: vault.plan grouped by kind in order:
//   1. "export"      -> "Convert 3MF to STL"
//   2. "duplicate"   -> "Duplicates"
//   3. "placeholder" -> "Broken downloads"
//   4. "move"        -> "Move into library"
// All 4 groups are collapsible sections; groups with > 10 rows start collapsed to the first 6 rows
// with a "Show all N" toggle button (and the group header chevron collapses/expands the group).
// Rows show source relative to $HOME ("~/Downloads/...") when outside managedRoot (or filename),
// target relative to vault.managedRoot ("→ Printer Upgrades/ENDER 3.../"), full paths in a ToolTip,
// and omit per-row reason for "export" and "move" where it repeats the group title.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: root
    color: "#0e0e10"

    property string previewPath: ""
    property bool waitingForApplyRebuild: false

    // Per-kind UI state: whether the group is collapsed (0 rows shown) or expanded to show all rows.
    property var groupCollapsedMap: ({})
    property var groupShowAllMap: ({})

    readonly property var planItems: vault.plan ? vault.plan : []

    readonly property int selectedCount: {
        const list = root.planItems
        var c = 0
        for (var i = 0; i < list.length; ++i) {
            if (list[i].selected)
                c++
        }
        return c
    }

    // Derive home prefix from vault.managedRoot or vault.importDirs so paths under $HOME format as "~/..."
    readonly property string homePrefix: {
        const mr = vault.managedRoot ? String(vault.managedRoot) : ""
        const idx = mr.indexOf("/Work/")
        if (idx > 0)
            return mr.substring(0, idx)
        const imp = (vault.importDirs && vault.importDirs.length > 0) ? String(vault.importDirs[0]) : ""
        const idx2 = imp.indexOf("/Downloads")
        if (idx2 > 0)
            return imp.substring(0, idx2)
        return ""
    }

    readonly property var kindOrder: [
        { kind: "export",      title: qsTr("Convert 3MF to STL") },
        { kind: "duplicate",   title: qsTr("Duplicates") },
        { kind: "placeholder", title: qsTr("Broken downloads") },
        { kind: "move",        title: qsTr("Move into library") }
    ]

    function formatSize(bytes) {
        translator.language
        if (!bytes || bytes <= 0) return "0 KB"
        if (bytes >= 1073741824)
            return qsTr("%1 GB").arg(Number(bytes / 1073741824).toLocaleString(Qt.locale(), 'f', 1))
        if (bytes >= 1048576)
            return qsTr("%1 MB").arg(Number(bytes / 1048576).toLocaleString(Qt.locale(), 'f', 1))
        return qsTr("%1 KB").arg(Number(Math.max(bytes / 1024, 0.1)).toLocaleString(Qt.locale(), 'f', 1))
    }

    function baseName(path) {
        if (!path) return ""
        const trimmed = path.endsWith("/") ? path.slice(0, -1) : path
        return trimmed.substring(trimmed.lastIndexOf("/") + 1)
    }

    function relativeToHome(path) {
        if (!path) return ""
        const hp = root.homePrefix
        if (hp !== "" && path.startsWith(hp + "/"))
            return "~/" + path.substring(hp.length + 1)
        return path
    }

    function relativeToManagedRoot(path) {
        if (!path) return ""
        const mr = vault.managedRoot ? String(vault.managedRoot) : ""
        if (mr !== "" && path.startsWith(mr + "/"))
            return path.substring(mr.length + 1)
        if (mr !== "" && path === mr)
            return "."
        return relativeToHome(path)
    }

    function sourceDisplay(item) {
        if (!item || !item.path) return ""
        const mr = vault.managedRoot ? String(vault.managedRoot) : ""
        // If inside managedRoot, show relative to managedRoot; otherwise relative to $HOME ("~/Downloads/...")
        if (mr !== "" && item.path.startsWith(mr + "/"))
            return item.path.substring(mr.length + 1)
        return relativeToHome(item.path)
    }

    function targetDescription(item) {
        if (!item) return ""
        if (item.kind === "duplicate") {
            return item.target ? qsTr("same as %1").arg(root.baseName(item.target)) : ""
        }
        if (item.target) {
            var rel = root.relativeToManagedRoot(item.target)
            if (item.kind === "export" && !rel.endsWith("/"))
                rel += "/"
            return "→ " + rel
        }
        return ""
    }

    function isGroupCollapsed(kind) {
        return Boolean(root.groupCollapsedMap[kind])
    }

    function toggleGroupCollapsed(kind) {
        var next = Object.assign({}, root.groupCollapsedMap)
        next[kind] = !Boolean(next[kind])
        root.groupCollapsedMap = next
    }

    function isGroupShowingAll(kind) {
        return Boolean(root.groupShowAllMap[kind])
    }

    function toggleGroupShowAll(kind) {
        var next = Object.assign({}, root.groupShowAllMap)
        next[kind] = !Boolean(next[kind])
        root.groupShowAllMap = next
    }

    function rowsForKind(k) {
        const list = root.planItems
        var out = []
        for (var i = 0; i < list.length; ++i) {
            if (list[i].kind === k) {
                out.push({
                    rowIndex: i,
                    kind: list[i].kind,
                    path: list[i].path ? list[i].path : "",
                    target: list[i].target ? list[i].target : "",
                    reason: list[i].reason ? list[i].reason : "",
                    size: list[i].size ? list[i].size : 0,
                    selected: Boolean(list[i].selected)
                })
            }
        }
        return out
    }

    function groupTotalSize(rows) {
        var total = 0
        for (var i = 0; i < rows.length; ++i)
            total += rows[i].size
        return total
    }

    function groupAllSelected(rows) {
        if (rows.length === 0) return false
        for (var i = 0; i < rows.length; ++i) {
            if (!rows[i].selected)
                return false
        }
        return true
    }

    // Automatically rebuild plan after applyPlan finishes.
    Connections {
        target: vault
        function onFinished(ok, message) {
            if (root.waitingForApplyRebuild) {
                root.waitingForApplyRebuild = false
                if (ok)
                    vault.buildPlan()
            }
        }
        function onPlanChanged() {
            const list = root.planItems
            if (list.length === 0) {
                root.previewPath = ""
                return
            }
            var found = false
            for (var i = 0; i < list.length; ++i) {
                if (list[i].path === root.previewPath) {
                    found = true
                    break
                }
            }
            if (!found && list[0].path)
                root.previewPath = list[0].path
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // --- Header bar ---
        Rectangle {
            Layout.fillWidth: true
            height: 44
            color: "#141417"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 10

                Text {
                    text: "⚠ " + qsTr("Clean up your library")
                    font.pixelSize: 14
                    font.bold: true
                    color: "#dcdce2"
                }

                Item { Layout.fillWidth: true }

                BusyIndicator {
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18
                    running: vault.planning || vault.busy
                    visible: vault.planning || vault.busy
                }

                // [Scan for changes]
                ToolButton {
                    flat: true
                    implicitHeight: 28
                    enabled: !vault.planning && !vault.busy
                    onClicked: vault.buildPlan()
                    contentItem: Text {
                        leftPadding: 10; rightPadding: 10
                        text: "↻ " + qsTr("Scan for changes")
                        font.pixelSize: 12
                        color: parent.enabled ? (parent.hovered ? "#ffffff" : "#dcdce2") : "#55555c"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: parent.hovered ? "#22222b" : "#18181e"
                        border.color: "#26262c"
                        border.width: 1
                    }
                }

                // [Apply N changes] -> opens confirm popup
                ToolButton {
                    flat: true
                    implicitHeight: 28
                    enabled: !vault.planning && !vault.busy && root.selectedCount > 0
                    onClicked: confirmApplyPopup.open()
                    contentItem: Text {
                        leftPadding: 12; rightPadding: 12
                        text: {
                            translator.language
                            return qsTr("Apply %n changes", "", root.selectedCount)
                        }
                        font.pixelSize: 12
                        font.bold: true
                        color: parent.enabled ? theme.accentForeground : "#55555c"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: parent.enabled ? theme.accent : "#1a1a20"
                        opacity: parent.hovered ? 0.92 : 1.0
                        border.color: parent.enabled ? theme.accent : "#26262c"
                        border.width: 1
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#26262c"
        }

        // --- Body: Split between Plan Groups List and Compact 3D Preview ---
        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal

            handle: Rectangle {
                implicitWidth: 4
                implicitHeight: 4
                color: SplitHandle.pressed || SplitHandle.hovered ? theme.accent : "#26262c"
            }

            // LEFT: Plan items grouped by kind
            Rectangle {
                SplitView.fillWidth: true
                SplitView.minimumWidth: 340
                color: "#111114"

                // Empty / Planning state
                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 32, 320)
                    spacing: 10
                    visible: root.planItems.length === 0

                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: vault.planning ? "⟳" : "✓"
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 24
                        color: vault.planning ? theme.accent : "#8a8a94"
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: vault.planning ? qsTr("Scanning library for cleanup changes…") : qsTr("Nothing to clean up")
                        font.pixelSize: 14
                        font.bold: true
                        color: "#dcdce2"
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        visible: !vault.planning
                        text: qsTr("Click \"Scan for changes\" to check for 3MF conversions, duplicates, broken downloads, or files to move into your library.")
                        font.pixelSize: 12
                        color: "#8a8a94"
                    }
                }

                // Grouped scroll view
                ScrollView {
                    id: planScroll
                    anchors.fill: parent
                    contentWidth: availableWidth
                    clip: true
                    visible: root.planItems.length > 0

                    ColumnLayout {
                        width: planScroll.availableWidth
                        spacing: 10

                        Item { Layout.preferredHeight: 4 }

                        Repeater {
                            model: root.kindOrder
                            delegate: ColumnLayout {
                                id: groupSection
                                Layout.fillWidth: true
                                Layout.leftMargin: 12
                                Layout.rightMargin: 12
                                spacing: 4

                                readonly property var groupRows: {
                                    root.planItems
                                    return root.rowsForKind(modelData.kind)
                                }
                                readonly property bool allChecked: root.groupAllSelected(groupRows)
                                readonly property real totalBytes: root.groupTotalSize(groupRows)
                                readonly property bool largeGroup: groupRows.length > 10
                                readonly property bool collapsed: {
                                    root.groupCollapsedMap
                                    return root.isGroupCollapsed(modelData.kind)
                                }
                                readonly property bool showingAll: {
                                    root.groupShowAllMap
                                    return !largeGroup || root.isGroupShowingAll(modelData.kind)
                                }
                                // Groups with > 10 rows default to collapsed so all 4 group headers are visible immediately.
                                readonly property bool rowsExpanded: {
                                    root.groupCollapsedMap
                                    root.groupShowAllMap
                                    if (root.groupCollapsedMap[modelData.kind] !== undefined)
                                        return !root.groupCollapsedMap[modelData.kind]
                                    if (largeGroup)
                                        return Boolean(root.groupShowAllMap[modelData.kind])
                                    return true
                                }

                                visible: groupRows.length > 0

                                // Group header
                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 34
                                    radius: Math.min(4, theme.radius)
                                    color: headerHover.hovered ? "#1d1d26" : "#18181f"
                                    border.color: "#26262c"
                                    border.width: 1

                                    HoverHandler { id: headerHover }

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 10
                                        anchors.rightMargin: 12
                                        spacing: 8

                                        // Group checkbox
                                        Rectangle {
                                            width: 16; height: 16
                                            radius: Math.min(3, theme.radius)
                                            color: groupSection.allChecked ? theme.accent : "#0e0e10"
                                            border.color: groupSection.allChecked ? theme.accent : "#55555c"
                                            border.width: 1

                                            Text {
                                                anchors.centerIn: parent
                                                visible: groupSection.allChecked
                                                text: "✓"
                                                font.pixelSize: 11
                                                font.bold: true
                                                color: theme.accentForeground
                                            }

                                            MouseArea {
                                                anchors.fill: parent
                                                enabled: !vault.busy
                                                onClicked: vault.setPlanKindSelected(modelData.kind, !groupSection.allChecked)
                                            }
                                        }

                                        // Collapse/expand chevron
                                        Text {
                                            text: groupSection.rowsExpanded ? "▾" : "▸"
                                            font.pixelSize: 12
                                            color: "#8a8a94"
                                        }

                                        Text {
                                            text: modelData.title
                                            font.pixelSize: 12
                                            font.bold: true
                                            color: "#dcdce2"
                                        }

                                        Text {
                                            text: "(" + groupSection.groupRows.length + ")"
                                            font.pixelSize: 11
                                            color: theme.accent
                                        }

                                        Item { Layout.fillWidth: true }

                                        // "Show all N" / "Collapse" button directly in header
                                        ToolButton {
                                            flat: true
                                            implicitHeight: 22
                                            onClicked: {
                                                if (groupSection.rowsExpanded) {
                                                    var cMap = Object.assign({}, root.groupCollapsedMap)
                                                    cMap[modelData.kind] = true
                                                    root.groupCollapsedMap = cMap
                                                } else {
                                                    var cMap2 = Object.assign({}, root.groupCollapsedMap)
                                                    cMap2[modelData.kind] = false
                                                    root.groupCollapsedMap = cMap2
                                                    var sMap = Object.assign({}, root.groupShowAllMap)
                                                    sMap[modelData.kind] = true
                                                    root.groupShowAllMap = sMap
                                                }
                                            }
                                            contentItem: Text {
                                                leftPadding: 6; rightPadding: 6
                                                text: groupSection.rowsExpanded
                                                    ? qsTr("Hide")
                                                    : qsTr("Show all %1").arg(groupSection.groupRows.length)
                                                font.pixelSize: 11
                                                color: theme.accent
                                                verticalAlignment: Text.AlignVCenter
                                            }
                                            background: Rectangle {
                                                radius: Math.min(3, theme.radius)
                                                color: parent.hovered ? "#252530" : "transparent"
                                            }
                                        }

                                        Text {
                                            text: root.formatSize(groupSection.totalBytes)
                                            font.pixelSize: 11
                                            color: "#8a8a94"
                                        }
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        z: -1
                                        onClicked: {
                                            if (groupSection.rowsExpanded) {
                                                var cMap = Object.assign({}, root.groupCollapsedMap)
                                                cMap[modelData.kind] = true
                                                root.groupCollapsedMap = cMap
                                            } else {
                                                var cMap2 = Object.assign({}, root.groupCollapsedMap)
                                                cMap2[modelData.kind] = false
                                                root.groupCollapsedMap = cMap2
                                                var sMap = Object.assign({}, root.groupShowAllMap)
                                                sMap[modelData.kind] = true
                                                root.groupShowAllMap = sMap
                                            }
                                        }
                                    }
                                }

                                // Group rows (visible when rowsExpanded)
                                Repeater {
                                    model: groupSection.rowsExpanded ? groupSection.groupRows : []
                                    delegate: Rectangle {
                                        id: planRowItem
                                        Layout.fillWidth: true
                                        height: 54
                                        radius: Math.min(4, theme.radius)
                                        readonly property bool isCurrent: root.previewPath === modelData.path
                                        readonly property bool showReasonText: modelData.kind !== "export" && modelData.kind !== "move" && modelData.reason !== ""
                                        color: isCurrent ? "#1e1e26" : (rowHover.hovered ? "#17171d" : "#141417")
                                        border.color: isCurrent ? theme.accent : "#26262c"
                                        border.width: 1

                                        HoverHandler { id: rowHover }

                                        ToolTip.visible: rowHover.hovered
                                        ToolTip.delay: 400
                                        ToolTip.text: modelData.path + (modelData.target ? ("\n→ " + modelData.target) : "")

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 12
                                            spacing: 10

                                            // Per-row checkbox
                                            Rectangle {
                                                width: 16; height: 16
                                                radius: Math.min(3, theme.radius)
                                                color: modelData.selected ? theme.accent : "#0e0e10"
                                                border.color: modelData.selected ? theme.accent : "#55555c"
                                                border.width: 1

                                                Text {
                                                    anchors.centerIn: parent
                                                    visible: modelData.selected
                                                    text: "✓"
                                                    font.pixelSize: 11
                                                    font.bold: true
                                                    color: theme.accentForeground
                                                }

                                                MouseArea {
                                                    anchors.fill: parent
                                                    enabled: !vault.busy
                                                    onClicked: vault.setPlanSelected(modelData.rowIndex, !modelData.selected)
                                                }
                                            }

                                            // Small thumbnail
                                            Rectangle {
                                                width: 38; height: 38
                                                radius: Math.min(3, theme.radius)
                                                color: "#0e0e10"
                                                border.color: "#26262c"
                                                border.width: 1
                                                clip: true

                                                Text {
                                                    anchors.centerIn: parent
                                                    visible: rowThumb.status !== Image.Ready
                                                    text: "3D"
                                                    font.family: "JetBrainsMono Nerd Font"
                                                    font.pixelSize: 10
                                                    color: "#55555c"
                                                }

                                                Image {
                                                    id: rowThumb
                                                    anchors.fill: parent
                                                    anchors.margins: 2
                                                    source: modelData.path ? ("image://thumbs/" + encodeURIComponent(modelData.path)) : ""
                                                    sourceSize: Qt.size(256, 256)
                                                    asynchronous: true
                                                    cache: true
                                                    fillMode: Image.PreserveAspectFit
                                                }
                                            }

                                            // Source path (relative to $HOME or managedRoot) + muted target line (relative to managedRoot)
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2

                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 8

                                                    Text {
                                                        Layout.fillWidth: true
                                                        text: root.sourceDisplay(modelData)
                                                        font.pixelSize: 12
                                                        font.bold: true
                                                        color: "#dcdce2"
                                                        elide: Text.ElideMiddle
                                                    }

                                                    Text {
                                                        visible: planRowItem.showReasonText
                                                        text: modelData.reason
                                                        font.pixelSize: 11
                                                        color: "#8a8a94"
                                                    }
                                                }

                                                Text {
                                                    Layout.fillWidth: true
                                                    text: root.targetDescription(modelData)
                                                    font.pixelSize: 11
                                                    color: "#8a8a94"
                                                    elide: Text.ElideMiddle
                                                }
                                            }

                                            // Size
                                            Text {
                                                text: root.formatSize(modelData.size)
                                                font.pixelSize: 11
                                                color: "#8a8a94"
                                            }
                                        }

                                        MouseArea {
                                            anchors.fill: parent
                                            z: -1
                                            onClicked: root.previewPath = modelData.path
                                        }
                                    }
                                }
                            }
                        }

                        Item { Layout.preferredHeight: 8 }
                    }
                }
            }

            // RIGHT: Compact 3D Preview Viewport
            Rectangle {
                SplitView.preferredWidth: Math.min(400, Math.max(260, root.width * 0.36))
                SplitView.minimumWidth: 220
                color: "#0e0e10"

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    Rectangle {
                        Layout.fillWidth: true
                        height: 32
                        color: "#141417"

                        Text {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            verticalAlignment: Text.AlignVCenter
                            text: root.previewPath !== "" ? root.baseName(root.previewPath) : qsTr("Preview")
                            font.pixelSize: 12
                            font.bold: root.previewPath !== ""
                            color: root.previewPath !== "" ? "#dcdce2" : "#8a8a94"
                            elide: Text.ElideMiddle
                        }

                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: 1
                            color: "#26262c"
                        }
                    }

                    ViewerPane {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        source: root.previewPath
                    }
                }
            }
        }
    }

    // --- Confirmation Popup before applying cleanup batch ---
    Popup {
        id: confirmApplyPopup
        anchors.centerIn: Overlay.overlay
        width: Math.min(420, root.width - 40)
        padding: 18
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            color: "#1b1b20"
            border.color: "#2c2c34"
            border.width: 1
            radius: Math.min(6, theme.radius)

            Rectangle {
                z: -1
                anchors.fill: parent
                anchors.topMargin: 3
                anchors.bottomMargin: -4
                anchors.leftMargin: -2
                anchors.rightMargin: -2
                radius: parent.radius + 1
                color: "#77000000"
            }
        }

        ColumnLayout {
            width: parent.width
            spacing: 12

            Text {
                Layout.fillWidth: true
                text: {
                    translator.language
                    return qsTr("Apply %n changes?", "", root.selectedCount)
                }
                font.pixelSize: 15
                font.bold: true
                color: "#dcdce2"
            }

            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Files go to MeshVault's trash for 10 days, and Ctrl+Z undoes the whole cleanup.")
                font.pixelSize: 12
                color: "#8a8a94"
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Item { Layout.fillWidth: true }

                ToolButton {
                    flat: true
                    implicitHeight: 28
                    onClicked: confirmApplyPopup.close()
                    contentItem: Text {
                        leftPadding: 12; rightPadding: 12
                        text: qsTr("Cancel")
                        font.pixelSize: 12
                        color: parent.hovered ? "#ffffff" : "#dcdce2"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: parent.hovered ? "#282832" : "#141417"
                        border.color: "#26262c"
                        border.width: 1
                    }
                }

                ToolButton {
                    flat: true
                    implicitHeight: 28
                    onClicked: {
                        confirmApplyPopup.close()
                        root.waitingForApplyRebuild = true
                        vault.applyPlan()
                    }
                    contentItem: Text {
                        leftPadding: 14; rightPadding: 14
                        text: qsTr("Apply")
                        font.pixelSize: 12
                        font.bold: true
                        color: theme.accentForeground
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: theme.accent
                        opacity: parent.hovered ? 0.92 : 1.0
                        border.color: theme.accent
                        border.width: 1
                    }
                }
            }
        }
    }
}
