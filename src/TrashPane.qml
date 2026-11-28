// TrashPane.qml — Phase 2 Trash view.
// Lists vault.trashItems: [{id, name, originalPath, storedPath, trashedAt, daysLeft, size, reason}].
// Thumbnail via "image://thumbs/" + encodeURIComponent(storedPath), name, original folder (muted),
// "N days left", size.
// Multi-select (Ctrl/Shift click, Ctrl+A); [Restore] (vault.restore(ids)), Enter restores.
// Footer: total size + "Items are deleted for good after 10 days" + [Empty expired] (vault.purgeNow).
// Clicking an item previews it in a compact ViewerPane on the right.
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: root
    color: "#0e0e10"
    focus: true

    property var selectedIds: []
    property int anchorIndex: -1
    property string previewPath: ""

    readonly property var items: vault.trashItems ? vault.trashItems : []

    function formatSize(bytes) {
        translator.language
        if (!bytes || bytes <= 0) return "0 KB"
        if (bytes >= 1073741824)
            return qsTr("%1 GB").arg(Number(bytes / 1073741824).toLocaleString(Qt.locale(), 'f', 1))
        if (bytes >= 1048576)
            return qsTr("%1 MB").arg(Number(bytes / 1048576).toLocaleString(Qt.locale(), 'f', 1))
        return qsTr("%1 KB").arg(Number(Math.max(bytes / 1024, 0.1)).toLocaleString(Qt.locale(), 'f', 1))
    }

    function parentFolder(path) {
        if (!path) return ""
        const idx = path.lastIndexOf("/")
        const dir = idx > 0 ? path.substring(0, idx) : path
        // Inside the library, the folder relative to it reads best; elsewhere "~/…".
        const root = vault.managedRoot
        if (root && (dir === root || dir.startsWith(root + "/")))
            return dir === root ? qsTr("Library") : dir.substring(root.length + 1)
        const home = StandardPaths.writableLocation(StandardPaths.HomeLocation).toString().replace("file://", "")
        return home && dir.startsWith(home) ? "~" + dir.substring(home.length) : dir
    }

    function isIdSelected(id) {
        return root.selectedIds.indexOf(id) >= 0
    }

    function selectSingle(index) {
        const list = root.items
        if (index < 0 || index >= list.length)
            return
        const item = list[index]
        root.anchorIndex = index
        root.selectedIds = [item.id]
        root.previewPath = item.storedPath ? item.storedPath : ""
    }

    function toggleSelect(index) {
        const list = root.items
        if (index < 0 || index >= list.length)
            return
        const item = list[index]
        root.anchorIndex = index
        var next = root.selectedIds.slice()
        const pos = next.indexOf(item.id)
        if (pos >= 0)
            next.splice(pos, 1)
        else
            next.push(item.id)
        root.selectedIds = next
        root.previewPath = item.storedPath ? item.storedPath : ""
    }

    function selectRange(index) {
        const list = root.items
        if (index < 0 || index >= list.length)
            return
        const start = root.anchorIndex >= 0 ? Math.min(root.anchorIndex, index) : index
        const end = root.anchorIndex >= 0 ? Math.max(root.anchorIndex, index) : index
        var next = []
        for (var i = start; i <= end; ++i) {
            if (list[i] && list[i].id)
                next.push(list[i].id)
        }
        root.selectedIds = next
        root.previewPath = list[index].storedPath ? list[index].storedPath : ""
    }

    function selectAll() {
        const list = root.items
        var next = []
        for (var i = 0; i < list.length; ++i) {
            if (list[i] && list[i].id)
                next.push(list[i].id)
        }
        root.selectedIds = next
        if (list.length > 0 && root.previewPath === "")
            root.previewPath = list[0].storedPath ? list[0].storedPath : ""
    }

    function restoreSelected() {
        if (vault.busy || root.selectedIds.length === 0)
            return
        vault.restore(root.selectedIds)
    }

    Connections {
        target: vault
        function onTrashChanged() {
            const list = root.items
            var validIds = []
            var keepPreview = false
            for (var i = 0; i < list.length; ++i) {
                if (root.selectedIds.indexOf(list[i].id) >= 0)
                    validIds.push(list[i].id)
                if (list[i].storedPath === root.previewPath)
                    keepPreview = true
            }
            if (validIds.length === 0 && list.length > 0 && list[0].id) {
                validIds = [list[0].id]
                root.anchorIndex = 0
            }
            root.selectedIds = validIds
            if (!keepPreview)
                root.previewPath = (list.length > 0 && list[0].storedPath) ? list[0].storedPath : ""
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
                    text: "🗑 " + qsTr("Trash")
                    font.pixelSize: 14
                    font.bold: true
                    color: "#dcdce2"
                }

                Text {
                    visible: root.selectedIds.length > 0
                    text: {
                        translator.language
                        return qsTr("%n selected", "", root.selectedIds.length)
                    }
                    font.pixelSize: 12
                    color: "#8a8a94"
                }

                Item { Layout.fillWidth: true }

                ToolButton {
                    flat: true
                    implicitHeight: 28
                    visible: root.items.length > 0
                    enabled: !vault.busy
                    onClicked: root.selectAll()
                    contentItem: Text {
                        leftPadding: 10; rightPadding: 10
                        text: qsTr("Select all") + " (Ctrl+A)"
                        font.pixelSize: 11
                        color: parent.hovered ? "#ffffff" : "#dcdce2"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: parent.hovered ? "#22222b" : "#18181e"
                        border.color: "#26262c"
                        border.width: 1
                    }
                }

                ToolButton {
                    flat: true
                    implicitHeight: 28
                    enabled: !vault.busy && root.selectedIds.length > 0
                    onClicked: root.restoreSelected()
                    contentItem: Text {
                        leftPadding: 12; rightPadding: 12
                        text: qsTr("Restore")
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

        // --- Body: Split between Trash list and 3D Preview ---
        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal

            handle: Rectangle {
                implicitWidth: 4
                implicitHeight: 4
                color: SplitHandle.pressed || SplitHandle.hovered ? theme.accent : "#26262c"
            }

            // LEFT: Trashed files list
            Rectangle {
                SplitView.fillWidth: true
                SplitView.minimumWidth: 340
                color: "#111114"

                // Empty state
                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 32, 280)
                    spacing: 10
                    visible: root.items.length === 0

                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: "🗑"
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 24
                        color: "#8a8a94"
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Trash is empty")
                        font.pixelSize: 14
                        font.bold: true
                        color: "#dcdce2"
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        text: qsTr("Items are deleted for good after 10 days")
                        font.pixelSize: 12
                        color: "#8a8a94"
                    }
                }

                ListView {
                    id: trashList
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 6
                    clip: true
                    visible: root.items.length > 0
                    model: root.items
                    boundsBehavior: Flickable.StopAtBounds

                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                    delegate: Rectangle {
                        width: trashList.width
                        height: 54
                        radius: Math.min(4, theme.radius)
                        readonly property bool isSelected: {
                            root.selectedIds
                            return root.isIdSelected(modelData.id)
                        }
                        color: isSelected ? "#1e1e26" : (itemHover.hovered ? "#17171d" : "#141417")
                        border.color: isSelected ? theme.accent : "#26262c"
                        border.width: isSelected ? 1.5 : 1

                        HoverHandler { id: itemHover }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 12
                            spacing: 10

                            // Thumbnail from storedPath
                            Rectangle {
                                width: 38; height: 38
                                radius: Math.min(3, theme.radius)
                                color: "#0e0e10"
                                border.color: "#26262c"
                                border.width: 1
                                clip: true

                                Text {
                                    anchors.centerIn: parent
                                    visible: trashThumb.status !== Image.Ready
                                    text: "3D"
                                    font.family: "JetBrainsMono Nerd Font"
                                    font.pixelSize: 10
                                    color: "#55555c"
                                }

                                Image {
                                    id: trashThumb
                                    anchors.fill: parent
                                    anchors.margins: 2
                                    source: modelData.storedPath ? ("image://thumbs/" + encodeURIComponent(modelData.storedPath)) : ""
                                    sourceSize: Qt.size(256, 256)
                                    asynchronous: true
                                    cache: true
                                    fillMode: Image.PreserveAspectFit
                                    smooth: true
                                }
                            }

                            // Name + original folder
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.name ? modelData.name : ""
                                    font.pixelSize: 12
                                    font.bold: true
                                    color: "#dcdce2"
                                    elide: Text.ElideMiddle
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: root.parentFolder(modelData.originalPath)
                                    font.pixelSize: 11
                                    color: "#8a8a94"
                                    elide: Text.ElideMiddle
                                }
                            }

                            // Days left pill
                            Rectangle {
                                height: 20
                                width: daysLabel.implicitWidth + 12
                                radius: Math.min(3, theme.radius)
                                color: "#1c1c22"
                                border.color: "#26262c"
                                border.width: 1

                                Text {
                                    id: daysLabel
                                    anchors.centerIn: parent
                                    text: {
                                        translator.language
                                        const d = modelData.daysLeft !== undefined ? Number(modelData.daysLeft) : 10
                                        return qsTr("%n days left", "", d)
                                    }
                                    font.pixelSize: 11
                                    color: (modelData.daysLeft !== undefined && modelData.daysLeft <= 2) ? "#f59e0b" : "#8a8a94"
                                }
                            }

                            // Size
                            Text {
                                text: root.formatSize(modelData.size)
                                font.pixelSize: 11
                                color: "#8a8a94"
                                Layout.preferredWidth: 56
                                horizontalAlignment: Text.AlignRight
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: function(mouse) {
                                if (mouse.modifiers & Qt.ShiftModifier)
                                    root.selectRange(index)
                                else if (mouse.modifiers & Qt.ControlModifier)
                                    root.toggleSelect(index)
                                else
                                    root.selectSingle(index)
                            }
                        }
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
                            text: root.previewPath !== ""
                                ? root.previewPath.substring(root.previewPath.lastIndexOf("/") + 1)
                                : qsTr("Preview")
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

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#26262c"
        }

        // --- Footer: total size + 10-day retention note + [Empty expired] ---
        Rectangle {
            Layout.fillWidth: true
            height: 36
            color: "#141417"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 12

                Text {
                    text: root.formatSize(vault.trashSize)
                    font.pixelSize: 11
                    font.bold: true
                    color: "#dcdce2"
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTr("Items are deleted for good after 10 days")
                    font.pixelSize: 11
                    color: "#8a8a94"
                    elide: Text.ElideRight
                }

                ToolButton {
                    flat: true
                    implicitHeight: 24
                    enabled: !vault.busy && root.items.length > 0
                    onClicked: vault.purgeNow()
                    contentItem: Text {
                        leftPadding: 10; rightPadding: 10
                        text: qsTr("Empty expired")
                        font.pixelSize: 11
                        color: parent.enabled ? (parent.hovered ? "#ffffff" : "#dcdce2") : "#55555c"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: parent.hovered ? "#22222b" : "#18181e"
                        border.color: "#26262c"
                        border.width: 1
                    }
                }
            }
        }
    }
}
