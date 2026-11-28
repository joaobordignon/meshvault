// LibraryPane.qml — thumbnail grid strip (middle column of the Explorer UI).
// Displays cards with async CPU thumbnails ("image://thumbs/" + encodeURIComponent(path)),
// 2-line elided filename (11 px), format badge, hover favorite star, and health indicator dot.
// Right-clicking a card opens a context menu with Rename, Export to STL (for 3MF),
// Favorite, Show in folder, and Trash (gated by vault.canModify(path) and !vault.busy).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: root
    color: "#111114"

    signal fileSelected(string path)
    signal clearFiltersRequested()
    signal renameRequested(string path)
    signal trashRequested(string path)
    signal exportStlRequested(string path, bool trashSource)
    signal tagWithAiRequested(string path)

    property string currentPath: ""
    property string activeSection: "all" // "inbox", "all", "favorites", "recent", "cleanup", "trash", "online"
    property int badgeRevision: 0
    property int cardSize: 124
    readonly property int minCardSize: 92
    readonly property int maxCardSize: 220

    readonly property bool isPlaceholderSection: activeSection === "inbox" ||
                                                 activeSection === "online"

    property string contextMenuPath: ""
    readonly property bool contextModifiable: contextMenuPath !== "" && vault.canModify(contextMenuPath)
    readonly property bool contextIs3mf: contextMenuPath.toLowerCase().endsWith(".3mf")

    function zoomInCards() {
        root.cardSize = Math.min(root.maxCardSize, root.cardSize + 16)
    }

    function zoomOutCards() {
        root.cardSize = Math.max(root.minCardSize, root.cardSize - 16)
    }

    function selectIndex(idx) {
        if (root.isPlaceholderSection || grid.count === 0)
            return
        const clamped = Math.max(0, Math.min(grid.count - 1, idx))
        grid.currentIndex = clamped
        grid.positionViewAtIndex(clamped, GridView.Contain)
        const entry = library.get(clamped)
        if (entry && entry.path)
            root.fileSelected(entry.path)
    }

    function moveLeft() {
        if (grid.count === 0) return
        selectIndex(grid.currentIndex <= 0 ? 0 : grid.currentIndex - 1)
    }

    function moveRight() {
        if (grid.count === 0) return
        selectIndex(grid.currentIndex < 0 ? 0 : Math.min(grid.count - 1, grid.currentIndex + 1))
    }

    function moveUp() {
        if (grid.count === 0) return
        const cols = Math.max(1, grid.cols)
        selectIndex(grid.currentIndex < 0 ? 0 : Math.max(0, grid.currentIndex - cols))
    }

    function moveDown() {
        if (grid.count === 0) return
        const cols = Math.max(1, grid.cols)
        selectIndex(grid.currentIndex < 0 ? 0 : Math.min(grid.count - 1, grid.currentIndex + cols))
    }

    function openSelected() {
        if (root.isPlaceholderSection || grid.count === 0)
            return
        const idx = grid.currentIndex >= 0 ? grid.currentIndex : 0
        selectIndex(idx)
    }

    function toggleFavoriteSelected() {
        if (root.currentPath !== "") {
            library.toggleFavorite(root.currentPath)
        } else if (grid.currentIndex >= 0 && grid.currentIndex < grid.count) {
            const entry = library.get(grid.currentIndex)
            if (entry && entry.path)
                library.toggleFavorite(entry.path)
        }
    }

    // Returns the path of the next (or previous) card to select when trashing `trashedPath`.
    function nextPathAfter(trashedPath) {
        if (grid.count <= 1)
            return ""
        var idx = library.indexOf(trashedPath)
        if (idx < 0)
            idx = grid.currentIndex
        if (idx < 0)
            return ""
        const nextIdx = (idx + 1 < grid.count) ? (idx + 1) : (idx - 1)
        const entry = library.get(nextIdx)
        return (entry && entry.path) ? entry.path : ""
    }

    function syncCurrentPath() {
        if (!root.currentPath)
            return
        const idx = library.indexOf(root.currentPath)
        if (idx >= 0) {
            grid.currentIndex = idx
            Qt.callLater(function() {
                if (grid.currentIndex >= 0 && grid.currentIndex < grid.count)
                    grid.positionViewAtIndex(grid.currentIndex, GridView.Contain)
            })
        }
    }

    onCurrentPathChanged: syncCurrentPath()

    Connections {
        target: library
        function onModelReset() {
            if (root.currentPath !== "") {
                const idx = library.indexOf(root.currentPath)
                if (idx >= 0) {
                    grid.currentIndex = idx
                    Qt.callLater(function() {
                        if (grid.currentIndex >= 0 && grid.currentIndex < grid.count)
                            grid.positionViewAtIndex(grid.currentIndex, GridView.Contain)
                    })
                } else if (grid.count > 0) {
                    const clamped = Math.max(0, Math.min(grid.count - 1, grid.currentIndex >= 0 ? grid.currentIndex : 0))
                    grid.currentIndex = clamped
                    const entry = library.get(clamped)
                    if (entry && entry.path)
                        root.fileSelected(entry.path)
                } else {
                    grid.currentIndex = -1
                }
            } else if (grid.count > 0 && grid.currentIndex < 0) {
                grid.currentIndex = 0
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // --- Main content area: Grid or Empty/Placeholder State ---
        Item {
            id: gridContainer
            Layout.fillWidth: true
            Layout.fillHeight: true

            GridView {
                id: grid
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 4
                anchors.topMargin: 4
                anchors.bottomMargin: 4
                clip: true
                visible: !root.isPlaceholderSection && library.count > 0
                model: library

                readonly property int cols: Math.max(1, Math.floor(width / root.cardSize))
                cellWidth: Math.floor(width / cols)
                cellHeight: cellWidth + 34
                currentIndex: -1
                highlightFollowsCurrentItem: false
                boundsBehavior: Flickable.StopAtBounds

                onWidthChanged: {
                    if (currentIndex >= 0 && currentIndex < count)
                        Qt.callLater(function() { grid.positionViewAtIndex(grid.currentIndex, GridView.Contain) })
                }

                ScrollBar.vertical: ScrollBar {
                    policy: ScrollBar.AsNeeded
                }
                ScrollBar.horizontal: null

                // Ctrl + mouse wheel adjusts thumbnail card size.
                WheelHandler {
                    acceptedModifiers: Qt.ControlModifier
                    onWheel: function(event) {
                        if (event.angleDelta.y > 0)
                            root.zoomInCards()
                        else if (event.angleDelta.y < 0)
                            root.zoomOutCards()
                        event.accepted = true
                    }
                }

                delegate: Item {
                    id: cardDelegate
                    width: grid.cellWidth
                    height: grid.cellHeight

                    readonly property bool isSelected: (root.currentPath !== "" && root.currentPath === model.path) ||
                                                       (root.currentPath === "" && GridView.isCurrentItem)
                    readonly property bool hasHealthWarning: model.health && model.health.length > 0

                    Rectangle {
                        id: cardBox
                        anchors.fill: parent
                        anchors.margins: 3
                        radius: Math.min(4, theme.radius)
                        color: cardDelegate.isSelected ? "#1e1e26" : (cardHover.hovered ? "#18181e" : "#141417")
                        border.color: cardDelegate.isSelected ? theme.accent : (cardHover.hovered ? "#34343d" : "#26262c")
                        border.width: cardDelegate.isSelected ? 1.5 : 1

                        HoverHandler {
                            id: cardHover
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 5
                            spacing: 4

                            // Square thumbnail frame
                            Rectangle {
                                id: thumbFrame
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                radius: Math.min(3, theme.radius)
                                color: "#0e0e10"
                                clip: true

                                // Subtle format letter fallback while loading or on error
                                Text {
                                    anchors.centerIn: parent
                                    visible: thumbImage.status !== Image.Ready
                                    text: model.ext ? model.ext.toUpperCase() : "3D"
                                    font.family: "JetBrainsMono Nerd Font"
                                    font.pixelSize: 16
                                    font.bold: true
                                    color: "#383842"
                                }

                                Image {
                                    id: thumbImage
                                    anchors.fill: parent
                                    anchors.margins: 3
                                    source: model.path ? ("image://thumbs/" + encodeURIComponent(model.path)) : ""
                                    sourceSize: Qt.size(256, 256)
                                    asynchronous: true
                                    cache: true
                                    fillMode: Image.PreserveAspectFit
                                    smooth: true
                                }

                                // Format badge (top-left)
                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.margins: 4
                                    width: extText.implicitWidth + 6
                                    height: 14
                                    radius: Math.min(2, theme.radius)
                                    color: "#cc141417"
                                    border.color: "#26262c"
                                    border.width: 1

                                    Text {
                                        id: extText
                                        anchors.centerIn: parent
                                        text: model.ext ? model.ext.toUpperCase() : ""
                                        font.pixelSize: 9
                                        font.bold: true
                                        color: "#8a8a94"
                                    }
                                }

                                // Health dot (bottom-left)
                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.bottom: parent.bottom
                                    anchors.margins: 5
                                    width: 6
                                    height: 6
                                    radius: 3
                                    color: "#ef4444"
                                    visible: cardDelegate.hasHealthWarning
                                }

                                // Favorite star button (top-right, visible when favorited or hovered)
                                Rectangle {
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 3
                                    width: 20
                                    height: 20
                                    radius: Math.min(3, theme.radius)
                                    color: starMouse.containsMouse ? "#dd22222a" : "#99141417"
                                    visible: model.favorite || cardHover.hovered || starMouse.containsMouse

                                    Text {
                                        anchors.centerIn: parent
                                        text: model.favorite ? "★" : "☆"
                                        font.pixelSize: 12
                                        color: model.favorite ? theme.accent : "#8a8a94"
                                    }

                                    MouseArea {
                                        id: starMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        onClicked: function(mouse) {
                                            library.toggleFavorite(model.path)
                                            mouse.accepted = true
                                        }
                                    }
                                }
                            }

                            // 2-line elided filename (11 px)
                            Text {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 26
                                text: model.name
                                font.pixelSize: 11
                                color: cardDelegate.isSelected ? "#ffffff" : "#dcdce2"
                                elide: Text.ElideRight
                                wrapMode: Text.WrapAnywhere
                                maximumLineCount: 2
                                lineHeight: 1.05
                                verticalAlignment: Text.AlignTop
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            z: -1
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: function(mouse) {
                                grid.currentIndex = index
                                root.fileSelected(model.path)
                                if (mouse.button === Qt.RightButton) {
                                    root.contextMenuPath = model.path
                                    const pt = cardBox.mapToItem(gridContainer, mouse.x, mouse.y)
                                    cardContextMenu.x = Math.max(4, Math.min(gridContainer.width - cardContextMenu.width - 4, pt.x))
                                    cardContextMenu.y = Math.max(4, Math.min(gridContainer.height - cardContextMenu.implicitHeight - 4, pt.y))
                                    cardContextMenu.open()
                                }
                            }
                        }
                    }
                }
            }

            // --- Right-click Context Menu on Grid Cards ---
            Popup {
                id: cardContextMenu
                width: 236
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

                    component ContextRow: Rectangle {
                        id: ctxRow
                        property string labelText: ""
                        property string shortcutText: ""
                        property bool rowEnabled: true
                        property string disabledTip: ""
                        signal triggered()

                        Layout.fillWidth: true
                        height: visible ? 30 : 0
                        radius: Math.min(4, theme.radius)
                        color: (ctxRow.rowEnabled && ctxMouse.containsMouse) ? "#282832" : "transparent"

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            spacing: 8

                            Text {
                                Layout.fillWidth: true
                                text: ctxRow.labelText
                                font.pixelSize: 12
                                color: !ctxRow.rowEnabled ? "#55555c" : (ctxMouse.containsMouse ? "#ffffff" : "#dcdce2")
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }

                            Text {
                                visible: ctxRow.shortcutText !== ""
                                text: ctxRow.shortcutText
                                font.family: "JetBrainsMono Nerd Font"
                                font.pixelSize: 10
                                color: "#8a8a94"
                                verticalAlignment: Text.AlignVCenter
                            }
                        }

                        MouseArea {
                            id: ctxMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: {
                                if (ctxRow.rowEnabled) {
                                    cardContextMenu.close()
                                    ctxRow.triggered()
                                }
                            }
                            ToolTip.visible: containsMouse && !ctxRow.rowEnabled && ctxRow.disabledTip !== ""
                            ToolTip.text: ctxRow.disabledTip
                        }
                    }

                    ContextRow {
                        labelText: qsTr("Rename")
                        shortcutText: "F2"
                        rowEnabled: !vault.busy && root.contextModifiable
                        disabledTip: !root.contextModifiable
                            ? qsTr("Outside your library folder — MeshVault only indexes it")
                            : ""
                        onTriggered: root.renameRequested(root.contextMenuPath)
                    }

                    ContextRow {
                        visible: root.contextIs3mf
                        labelText: qsTr("Export STL beside it")
                        rowEnabled: !vault.busy && root.contextModifiable
                        disabledTip: !root.contextModifiable
                            ? qsTr("Outside your library folder — MeshVault only indexes it")
                            : ""
                        onTriggered: root.exportStlRequested(root.contextMenuPath, false)
                    }

                    ContextRow {
                        visible: root.contextIs3mf
                        labelText: qsTr("Export STL and trash the 3MF")
                        rowEnabled: !vault.busy && root.contextModifiable
                        disabledTip: !root.contextModifiable
                            ? qsTr("Outside your library folder — MeshVault only indexes it")
                            : ""
                        onTriggered: root.exportStlRequested(root.contextMenuPath, true)
                    }

                    ContextRow {
                        visible: tagger.hasKey
                        labelText: qsTr("Tag with AI")
                        rowEnabled: !tagger.running && !vault.busy
                        onTriggered: root.tagWithAiRequested(root.contextMenuPath)
                    }

                    ContextRow {
                        labelText: qsTr("Toggle favorite")
                        shortcutText: "F"
                        rowEnabled: true
                        onTriggered: library.toggleFavorite(root.contextMenuPath)
                    }

                    ContextRow {
                        labelText: qsTr("Show in folder")
                        rowEnabled: true
                        onTriggered: launcher.send("folder", root.contextMenuPath)
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 1
                        color: "#26262c"
                    }

                    ContextRow {
                        labelText: qsTr("Move to trash")
                        shortcutText: "Del"
                        rowEnabled: !vault.busy && root.contextModifiable
                        disabledTip: !root.contextModifiable
                            ? qsTr("Outside your library folder — MeshVault only indexes it")
                            : ""
                        onTriggered: root.trashRequested(root.contextMenuPath)
                    }
                }
            }

            // --- Placeholder section state (Inbox / Online) ---
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, 260)
                spacing: 10
                visible: root.isPlaceholderSection

                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: root.activeSection === "inbox" ? "↓" : "🌐"
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 24
                    color: "#8a8a94"
                }

                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: root.activeSection === "inbox" ? qsTr("Inbox") : qsTr("Online")
                    font.pixelSize: 14
                    font.bold: true
                    color: "#dcdce2"
                }

                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: qsTr("Coming in the next update")
                    font.pixelSize: 12
                    color: "#8a8a94"
                }
            }

            // --- Empty / No matches state ---
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, 260)
                spacing: 10
                visible: !root.isPlaceholderSection && library.count === 0

                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    font.pixelSize: 13
                    color: "#dcdce2"
                    text: library.scanning
                        ? qsTr("Scanning… %1").arg(library.scanned)
                        : (library.filter !== "" || library.view !== "")
                            ? qsTr("No matches for \"%1\"").arg(library.filter !== "" ? library.filter : library.view)
                            : qsTr("No mesh files indexed yet")
                }

                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    font.pixelSize: 11
                    color: "#8a8a94"
                    visible: !library.scanning && library.total === 0
                    text: qsTr("Scan your configured folders or add a directory below.")
                }

                ToolButton {
                    Layout.alignment: Qt.AlignHCenter
                    visible: !library.scanning && (library.filter !== "" || library.view !== "")
                    flat: true
                    text: qsTr("Clear filters")
                    onClicked: root.clearFiltersRequested()
                    contentItem: Text {
                        leftPadding: 10; rightPadding: 10
                        text: parent.text
                        font.pixelSize: 12
                        color: theme.accent
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: parent.hovered ? "#22222a" : "#18181e"
                        border.color: theme.accent
                        border.width: 1
                    }
                }

                ToolButton {
                    Layout.alignment: Qt.AlignHCenter
                    visible: !library.scanning && library.total === 0
                    flat: true
                    text: qsTr("Scan")
                    onClicked: library.scan()
                    contentItem: Text {
                        leftPadding: 10; rightPadding: 10
                        text: parent.text
                        font.pixelSize: 12
                        color: theme.accent
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: parent.hovered ? "#22222a" : "#18181e"
                        border.color: theme.accent
                        border.width: 1
                    }
                }
            }
        }

        // Hairline separator above footer
        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#26262c"
        }

        // --- Footer: count, scanning progress, card size buttons, scan button ---
        Rectangle {
            Layout.fillWidth: true
            height: 32
            color: "#141417"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                spacing: 6

                Text {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: {
                        translator.language
                        return library.scanning
                            ? qsTr("Scanning… %1").arg(library.scanned)
                            : qsTr("%n files", "", library.count)
                    }
                    font.pixelSize: 11
                    color: "#8a8a94"
                    verticalAlignment: Text.AlignVCenter
                }

                ToolButton {
                    flat: true
                    implicitWidth: 22
                    implicitHeight: 22
                    onClicked: root.zoomOutCards()
                    contentItem: Text {
                        text: "−"
                        font.pixelSize: 13
                        color: parent.hovered ? "#dcdce2" : "#8a8a94"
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
                    implicitWidth: 22
                    implicitHeight: 22
                    onClicked: root.zoomInCards()
                    contentItem: Text {
                        text: "+"
                        font.pixelSize: 13
                        color: parent.hovered ? "#dcdce2" : "#8a8a94"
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
                    implicitHeight: 24
                    enabled: !library.scanning && !vault.busy
                    text: qsTr("Scan")
                    onClicked: library.scan()
                    contentItem: Text {
                        leftPadding: 6; rightPadding: 6
                        text: "↻ " + parent.text
                        font.pixelSize: 11
                        color: parent.enabled ? (parent.hovered ? "#ffffff" : "#dcdce2") : "#55555c"
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: parent.hovered ? "#22222a" : "#1a1a20"
                        border.color: "#26262c"
                        border.width: 1
                    }
                }
            }
        }
    }
}
