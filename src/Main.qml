// Main.qml — the single MeshVault Explorer window (v2 phase 2).
// Layout:
//   Top:    Search bar (query syntax, 120 ms debounce, result count, [Advanced ▾] filter popup)
//           + Slim busy progress bar while vault.busy (vault.status, progress/progressTotal, Cancel)
//   Left:   Smart-view sidebar (Inbox, All, Favorites, Recent, Cleanup, Trash [badge = vault.trashItems.length], Online + Top tags)
//   Right:  Main content area switching between:
//           - Explorer SplitView (LibraryPane grid strip + Viewport toolbar + 3D ViewerPane + InfoPanel)
//           - CleanupPane review screen (when sidebar "Cleanup" is active)
//           - TrashPane restore/purge screen (when sidebar "Trash" is active)
//   Overlays: Inline Rename dialog (F2), generalized Toast with Undo button (Ctrl+Z), HelpOverlay (?).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: root
    width: 1280
    height: 800
    minimumWidth: 760
    minimumHeight: 520
    visible: true
    title: qsTr("MeshVault")
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    // Mirror the whole UI for right-to-left languages.
    LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft ||
                             translator.language === "ar" ||
                             translator.language === "he" ||
                             translator.language === "fa" ||
                             translator.language === "ur"
    LayoutMirroring.childrenInherit: true

    // --- UI state ---
    property string currentPath: ""
    property bool showInfo: false
    property bool showHelp: false
    property string activeSection: "all" // "inbox", "all", "favorites", "recent", "cleanup", "aitags", "trash", "online"
    property int badgeRevision: 0
    property string renameTargetPath: ""

    readonly property bool isTyping: searchInput.activeFocus ||
                                     minSizeField.activeFocus ||
                                     maxSizeField.activeFocus ||
                                     minTriField.activeFocus ||
                                     maxTriField.activeFocus ||
                                     renameInput.activeFocus ||
                                     renamePopup.opened ||
                                     aiTagsPane.anyEditing

    Connections {
        target: library
        function onCountChanged() { root.badgeRevision++ }
        function onModelReset() { root.badgeRevision++ }
        function onDataChanged() { root.badgeRevision++ }
        function onFilterChanged() {
            if (searchInput.text !== library.filter && !searchInput.activeFocus)
                searchInput.text = library.filter
        }
    }

    Connections {
        target: vault
        function onFinished(ok, message) {
            const canOfferUndo = ok && vault.undoLabel !== ""
            root.showToast(message, !ok, canOfferUndo)
        }
        function onPlanChanged() { root.badgeRevision++ }
        function onTrashChanged() { root.badgeRevision++ }
    }

    Connections {
        target: tagger
        function onFailed(message) {
            root.showToast(message, true, false)
        }
        function onSuggestionsChanged() { root.badgeRevision++ }
        function onConfigChanged() { root.badgeRevision++ }
    }

    // --- Query manipulation helpers (Advanced popup & tag clicks write into the search bar) ---
    function setSearchTextImmediate(newText) {
        searchDebounce.stop()
        searchInput.text = newText
        library.filter = newText
    }

    function hasQueryToken(token) {
        const lower = searchInput.text.toLowerCase().trim()
        if (!lower) return false
        const parts = lower.split(/\s+/)
        return parts.indexOf(token.toLowerCase()) >= 0
    }

    function toggleQueryToken(token) {
        const raw = searchInput.text.trim()
        const parts = raw ? raw.split(/\s+/) : []
        const target = token.toLowerCase()
        var found = false
        var out = []
        for (var i = 0; i < parts.length; ++i) {
            if (parts[i].toLowerCase() === target) {
                found = true
            } else {
                out.push(parts[i])
            }
        }
        if (!found)
            out.push(token)
        setSearchTextImmediate(out.join(" "))
    }

    function setRangeToken(prefix, op, valStr) {
        const raw = searchInput.text.trim()
        const parts = raw ? raw.split(/\s+/) : []
        const pat = (prefix + op).toLowerCase()
        var out = []
        for (var i = 0; i < parts.length; ++i) {
            if (!parts[i].toLowerCase().startsWith(pat))
                out.push(parts[i])
        }
        const cleanVal = valStr.trim()
        if (cleanVal !== "")
            out.push(prefix + op + cleanVal)
        setSearchTextImmediate(out.join(" "))
    }

    function readRangeToken(prefix, op) {
        const raw = searchInput.text.trim()
        if (!raw) return ""
        const parts = raw.split(/\s+/)
        const pat = (prefix + op).toLowerCase()
        for (var i = 0; i < parts.length; ++i) {
            if (parts[i].toLowerCase().startsWith(pat))
                return parts[i].substring(pat.length)
        }
        return ""
    }

    function selectSection(section) {
        root.activeSection = section
        if (section === "all") {
            if (library.view !== "") library.view = ""
        } else if (section === "favorites") {
            library.view = ":favorites"
        } else if (section === "recent") {
            library.view = ":recent"
        } else if (section === "cleanup") {
            if (!vault.planning && (!vault.plan || vault.plan.length === 0))
                vault.buildPlan()
        }
    }

    function clearAllFilters() {
        searchDebounce.stop()
        searchInput.text = ""
        library.filter = ""
        root.activeSection = "all"
        library.view = ""
        library.sort = "name"
    }

    function showToast(msg, isError, showUndo) {
        toast.text = msg
        toast.isError = Boolean(isError)
        toast.showUndoButton = Boolean(showUndo) && vault.undoLabel !== ""
        toast.open(isError ? 7000 : (toast.showUndoButton ? 5000 : 1800))
    }

    function copyPathToClipboard() {
        if (root.currentPath === "") return
        launcher.copyToClipboard(root.currentPath)
        root.showToast(qsTr("Copied"), false, false)
    }

    function copyForAiAgent() {
        if (root.currentPath === "") return
        const summary = library.agentSummary(root.currentPath)
        launcher.copyToClipboard(summary !== "" ? summary : root.currentPath)
        root.showToast(qsTr("Copied"), false, false)
    }

    // --- Phase 2 File Actions: Rename, Trash, Export to STL ---
    function openRenameDialog(path) {
        const target = path || root.currentPath
        if (!target || vault.busy || !vault.canModify(target))
            return
        root.renameTargetPath = target
        const fileName = target.substring(target.lastIndexOf("/") + 1)
        renameInput.text = fileName
        renamePopup.open()
        renameInput.forceActiveFocus()
        const dotIdx = fileName.lastIndexOf(".")
        if (dotIdx > 0)
            renameInput.select(0, dotIdx)
        else
            renameInput.selectAll()
    }

    function commitRename() {
        const newName = renameInput.text.trim()
        const oldPath = root.renameTargetPath
        renamePopup.close()
        if (!oldPath || !newName)
            return
        const oldName = oldPath.substring(oldPath.lastIndexOf("/") + 1)
        if (newName === oldName)
            return
        const parentDir = oldPath.substring(0, oldPath.lastIndexOf("/") + 1)
        const expectedNewPath = parentDir + newName
        vault.rename(oldPath, newName)
        if (root.currentPath === oldPath)
            root.currentPath = expectedNewPath
    }

    function trashSingleFile(path) {
        const target = path || root.currentPath
        if (!target || vault.busy || !vault.canModify(target))
            return
        const nextPath = libraryPane.nextPathAfter(target)
        vault.trashFiles([target])
        if (root.currentPath === target && nextPath !== "")
            root.currentPath = nextPath
    }

    function triggerExportStl(path, trashSource) {
        const target = path || root.currentPath
        if (!target || vault.busy || !vault.canModify(target))
            return
        vault.exportStl(target, trashSource)
    }

    function triggerTagWithAi(path) {
        const target = path || root.currentPath
        if (!target)
            return
        root.selectSection("aitags")
        tagger.tagPaths([target])
    }

    // --- Keyboard Shortcuts ---
    Shortcut {
        sequence: "?"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: root.showHelp = !root.showHelp
    }
    Shortcut {
        sequence: "Q"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: Qt.quit()
    }
    Shortcut {
        sequence: "Ctrl+Q"
        context: Qt.ApplicationShortcut
        onActivated: Qt.quit()
    }
    Shortcut {
        sequences: ["/", "Ctrl+F"]
        context: Qt.ApplicationShortcut
        enabled: !renamePopup.opened
        onActivated: {
            searchInput.forceActiveFocus()
            searchInput.selectAll()
        }
    }
    Shortcut {
        sequence: "Esc"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (root.showHelp) {
                root.showHelp = false
            } else if (renamePopup.opened) {
                renamePopup.close()
            } else if (advancedPopup.opened) {
                advancedPopup.close()
            } else if (searchInput.activeFocus || searchInput.text !== "") {
                setSearchTextImmediate("")
                searchInput.focus = false
                libraryPane.forceActiveFocus()
            } else if (root.showInfo) {
                root.showInfo = false
            }
        }
    }
    Shortcut {
        sequence: "F2"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && root.activeSection !== "cleanup" && root.activeSection !== "aitags" && root.activeSection !== "trash"
        onActivated: root.openRenameDialog(root.currentPath)
    }
    Shortcut {
        sequence: "Delete"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && root.activeSection !== "cleanup" && root.activeSection !== "aitags" && root.activeSection !== "trash"
        onActivated: root.trashSingleFile(root.currentPath)
    }
    Shortcut {
        sequence: "Ctrl+Z"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && !vault.busy
        onActivated: vault.undo()
    }
    Shortcut {
        sequence: "Ctrl+A"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && root.activeSection === "trash"
        onActivated: trashPane.selectAll()
    }
    Shortcut {
        sequences: ["Left", "H"]
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && root.activeSection !== "cleanup" && root.activeSection !== "aitags" && root.activeSection !== "trash"
        onActivated: libraryPane.moveLeft()
    }
    Shortcut {
        sequence: "Right"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && root.activeSection !== "cleanup" && root.activeSection !== "aitags" && root.activeSection !== "trash"
        onActivated: libraryPane.moveRight()
    }
    Shortcut {
        sequence: "L"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: {
            if (root.currentPath !== "")
                launcher.send("layerling", root.currentPath)
            else
                libraryPane.moveRight()
        }
    }
    Shortcut {
        sequences: ["Up", "K"]
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && root.activeSection !== "cleanup" && root.activeSection !== "aitags" && root.activeSection !== "trash"
        onActivated: libraryPane.moveUp()
    }
    Shortcut {
        sequences: ["Down", "J"]
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && root.activeSection !== "cleanup" && root.activeSection !== "aitags" && root.activeSection !== "trash"
        onActivated: libraryPane.moveDown()
    }
    Shortcut {
        sequences: ["Return", "Enter", "Space"]
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: {
            if (root.activeSection === "trash")
                trashPane.restoreSelected()
            else if (root.activeSection !== "cleanup" && root.activeSection !== "aitags")
                libraryPane.openSelected()
        }
    }
    Shortcut {
        sequence: "O"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: if (root.currentPath !== "") launcher.send("orca", root.currentPath)
    }
    Shortcut {
        sequence: "Shift+O"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: if (root.currentPath !== "") openWithButton.openMenu()
    }
    Shortcut {
        sequence: "Ctrl+Shift+C"
        context: Qt.ApplicationShortcut
        onActivated: root.copyForAiAgent()
    }
    Shortcut {
        sequence: "Ctrl+C"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: root.copyPathToClipboard()
    }
    Shortcut {
        sequence: "Z"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: viewerPane.resetView()
    }
    Shortcut {
        sequence: "W"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: viewerPane.toggleWireframe()
    }
    Shortcut {
        sequence: "G"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: viewerPane.toggleGrid()
    }
    Shortcut {
        sequence: "I"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: root.showInfo = !root.showInfo
    }
    Shortcut {
        sequence: "F"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping
        onActivated: libraryPane.toggleFavoriteSelected()
    }
    Shortcut {
        sequence: "R"
        context: Qt.ApplicationShortcut
        enabled: !root.isTyping && !vault.busy
        onActivated: library.scan()
    }
    Shortcut {
        sequences: ["Ctrl+=", "Ctrl++"]
        context: Qt.ApplicationShortcut
        onActivated: libraryPane.zoomInCards()
    }
    Shortcut {
        sequence: "Ctrl+-"
        context: Qt.ApplicationShortcut
        onActivated: libraryPane.zoomOutCards()
    }

    // Debounce timer (120 ms) for search bar live filtering
    Timer {
        id: searchDebounce
        interval: 120
        repeat: false
        onTriggered: {
            if (library.filter !== searchInput.text)
                library.filter = searchInput.text
        }
    }

    // --- Main Explorer Layout ---
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // =====================================================================
        // 1. TOP BAR: Search field + result count + [Advanced ▾]
        // =====================================================================
        Rectangle {
            Layout.fillWidth: true
            height: 44
            color: "#141417"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 8

                // Search input container
                Rectangle {
                    Layout.fillWidth: true
                    height: 30
                    radius: Math.min(4, theme.radius)
                    color: "#0e0e10"
                    border.color: searchInput.activeFocus ? theme.accent : "#26262c"
                    border.width: 1

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 8
                        spacing: 8

                        Text {
                            text: "⌕"
                            font.family: "JetBrainsMono Nerd Font"
                            font.pixelSize: 14
                            color: searchInput.activeFocus ? theme.accent : "#8a8a94"
                        }

                        TextInput {
                            id: searchInput
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            verticalAlignment: TextInput.AlignVCenter
                            color: "#dcdce2"
                            selectionColor: theme.accent
                            selectedTextColor: theme.accentForeground
                            font.pixelSize: 13
                            clip: true
                            onTextEdited: searchDebounce.restart()
                            Keys.onReturnPressed: {
                                searchDebounce.stop()
                                library.filter = searchInput.text
                                libraryPane.forceActiveFocus()
                            }
                            Keys.onEnterPressed: {
                                searchDebounce.stop()
                                library.filter = searchInput.text
                                libraryPane.forceActiveFocus()
                            }

                            Text {
                                anchors.fill: parent
                                verticalAlignment: Text.AlignVCenter
                                visible: searchInput.text === ""
                                text: qsTr("Search models… (#tag  ext:3mf  cat:mechanical  size<50  tri>100k  is:fav  -word)")
                                color: "#686872"
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                        }

                        // Clear query button
                        ToolButton {
                            visible: searchInput.text !== ""
                            flat: true
                            implicitWidth: 20
                            implicitHeight: 20
                            onClicked: root.setSearchTextImmediate("")
                            contentItem: Text {
                                text: "✕"
                                font.pixelSize: 11
                                color: parent.hovered ? "#dcdce2" : "#8a8a94"
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                            background: Rectangle { color: "transparent" }
                        }

                        // Result count badge inside search box
                        Text {
                            text: {
                                translator.language
                                return qsTr("%n results", "", library.count)
                            }
                            font.pixelSize: 11
                            color: "#8a8a94"
                        }
                    }
                }

                // [Advanced ▾] dropdown trigger
                ToolButton {
                    id: advancedBtn
                    flat: true
                    implicitHeight: 30
                    onClicked: {
                        if (advancedPopup.opened) {
                            advancedPopup.close()
                        } else {
                            minSizeField.text = root.readRangeToken("size", ">")
                            maxSizeField.text = root.readRangeToken("size", "<")
                            minTriField.text = root.readRangeToken("tri", ">")
                            maxTriField.text = root.readRangeToken("tri", "<")
                            advancedPopup.open()
                        }
                    }
                    contentItem: Text {
                        leftPadding: 10
                        rightPadding: 10
                        text: qsTr("Advanced") + " ▾"
                        font.pixelSize: 12
                        color: advancedPopup.opened ? theme.accent : (parent.hovered ? "#ffffff" : "#dcdce2")
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: advancedPopup.opened ? "#22222a" : (parent.hovered ? "#1e1e26" : "#0e0e10")
                        border.color: advancedPopup.opened ? theme.accent : "#26262c"
                        border.width: 1
                    }
                }
            }
        }

        // Hairline under top bar
        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#26262c"
        }

        // =====================================================================
        // 1b. SLIM BUSY PROGRESS BAR (visible while vault.busy)
        // =====================================================================
        Rectangle {
            Layout.fillWidth: true
            height: 28
            visible: vault.busy
            color: "#18181f"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 12
                spacing: 10

                Text {
                    text: vault.status !== "" ? vault.status : qsTr("Working…")
                    font.pixelSize: 11
                    color: "#dcdce2"
                    elide: Text.ElideRight
                }

                Text {
                    visible: vault.progressTotal > 0
                    text: qsTr("%1 / %2").arg(vault.progress).arg(vault.progressTotal)
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 11
                    color: "#8a8a94"
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 4
                    radius: 2
                    color: "#26262c"
                    clip: true

                    Rectangle {
                        height: parent.height
                        radius: 2
                        color: theme.accent
                        width: vault.progressTotal > 0
                            ? Math.max(8, parent.width * (vault.progress / Math.max(1, vault.progressTotal)))
                            : parent.width * 0.35
                    }
                }

                ToolButton {
                    flat: true
                    implicitHeight: 20
                    onClicked: vault.cancel()
                    contentItem: Text {
                        leftPadding: 8; rightPadding: 8
                        text: qsTr("Cancel")
                        font.pixelSize: 11
                        color: parent.hovered ? "#ffffff" : "#dcdce2"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: parent.hovered ? "#282832" : "#202028"
                        border.color: "#34343f"
                        border.width: 1
                    }
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: "#26262c"
            }
        }

        // =====================================================================
        // 2. BODY: Sidebar | Explorer / CleanupPane / TrashPane
        // =====================================================================
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // -----------------------------------------------------------------
            // LEFT SIDEBAR: Smart views + count badges + Top tags
            // -----------------------------------------------------------------
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 164
                Layout.minimumWidth: 148
                Layout.maximumWidth: 200
                color: "#141417"

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 2

                    component NavRow: Rectangle {
                        id: navItem
                        property string sectionId: ""
                        property string iconText: ""
                        property string labelText: ""
                        property int badgeCount: -1
                        readonly property bool active: root.activeSection === sectionId

                        Layout.fillWidth: true
                        height: 28
                        radius: Math.min(4, theme.radius)
                        color: active ? "#22222b" : (navMouse.containsMouse ? "#1b1b22" : "transparent")
                        border.color: active ? theme.accent : "transparent"
                        border.width: active ? 1 : 0

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 8

                            Text {
                                text: navItem.iconText
                                font.family: "JetBrainsMono Nerd Font"
                                font.pixelSize: 12
                                color: navItem.active ? theme.accent : "#8a8a94"
                                Layout.preferredWidth: 16
                                horizontalAlignment: Text.AlignHCenter
                            }

                            Text {
                                Layout.fillWidth: true
                                text: navItem.labelText
                                font.pixelSize: 13
                                color: navItem.active ? "#ffffff" : "#dcdce2"
                                elide: Text.ElideRight
                            }

                            Text {
                                visible: navItem.badgeCount >= 0
                                text: navItem.badgeCount >= 0 ? String(navItem.badgeCount) : ""
                                font.pixelSize: 11
                                color: navItem.active ? theme.accent : "#8a8a94"
                            }
                        }

                        MouseArea {
                            id: navMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: root.selectSection(navItem.sectionId)
                        }
                    }

                    NavRow {
                        sectionId: "inbox"
                        iconText: "↓"
                        labelText: qsTr("Inbox")
                        badgeCount: -1
                    }
                    NavRow {
                        sectionId: "all"
                        iconText: "▤"
                        labelText: qsTr("All")
                        badgeCount: { root.badgeRevision; return library.viewCount("") }
                    }
                    NavRow {
                        sectionId: "favorites"
                        iconText: "★"
                        labelText: qsTr("Favorites")
                        badgeCount: { root.badgeRevision; return library.viewCount(":favorites") }
                    }
                    NavRow {
                        sectionId: "recent"
                        iconText: "◷"
                        labelText: qsTr("Recent")
                        badgeCount: { root.badgeRevision; return library.viewCount(":recent") }
                    }
                    NavRow {
                        sectionId: "cleanup"
                        iconText: "⚠"
                        labelText: qsTr("Cleanup")
                        badgeCount: {
                            root.badgeRevision
                            if (vault.plan && vault.plan.length > 0)
                                return vault.plan.length
                            return library.viewCount(":unhealthy") + library.viewCount(":duplicates")
                        }
                    }
                    NavRow {
                        sectionId: "aitags"
                        iconText: "✦"
                        labelText: qsTr("AI tags")
                        badgeCount: {
                            root.badgeRevision
                            return tagger.untaggedCount
                        }
                    }
                    NavRow {
                        sectionId: "trash"
                        iconText: "🗑"
                        labelText: qsTr("Trash")
                        badgeCount: {
                            root.badgeRevision
                            return vault.trashItems ? vault.trashItems.length : 0
                        }
                    }
                    NavRow {
                        sectionId: "online"
                        iconText: "🌐"
                        labelText: qsTr("Online")
                        badgeCount: -1
                    }

                    // Hairline divider before Tags
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        Layout.bottomMargin: 6
                        height: 1
                        color: "#26262c"
                    }

                    Label {
                        Layout.leftMargin: 6
                        text: qsTr("TAGS")
                        font.pixelSize: 10
                        font.bold: true
                        color: "#8a8a94"
                    }

                    // Scrollable Top Tags list
                    ListView {
                        id: sidebarTagsList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 2
                        boundsBehavior: Flickable.StopAtBounds
                        model: {
                            root.badgeRevision
                            return library.topTags(18)
                        }

                        delegate: Rectangle {
                            width: sidebarTagsList.width
                            height: 24
                            radius: Math.min(3, theme.radius)
                            readonly property bool tagActive: {
                                searchInput.text
                                return root.hasQueryToken("#" + modelData.tag)
                            }
                            color: tagActive ? "#22222b" : (sideTagMouse.containsMouse ? "#1b1b22" : "transparent")

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                spacing: 4

                                Text {
                                    Layout.fillWidth: true
                                    text: "#" + modelData.tag
                                    font.pixelSize: 12
                                    color: parent.parent.tagActive ? theme.accent : "#dcdce2"
                                    elide: Text.ElideRight
                                }

                                Text {
                                    text: String(modelData.count)
                                    font.pixelSize: 11
                                    color: "#8a8a94"
                                }
                            }

                            MouseArea {
                                id: sideTagMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: {
                                    if (root.activeSection === "cleanup" || root.activeSection === "aitags" || root.activeSection === "trash")
                                        root.selectSection("all")
                                    root.toggleQueryToken("#" + modelData.tag)
                                }
                            }
                        }
                    }
                }
            }

            // Hairline between sidebar and main content
            Rectangle {
                Layout.fillHeight: true
                width: 1
                color: "#26262c"
            }

            // -----------------------------------------------------------------
            // MAIN CONTENT AREA: switches between CleanupPane, TrashPane, and Explorer SplitView
            // -----------------------------------------------------------------
            Item {
                id: contentStack
                Layout.fillWidth: true
                Layout.fillHeight: true

                // A. Cleanup Review Screen
                CleanupPane {
                    id: cleanupPane
                    anchors.fill: parent
                    visible: root.activeSection === "cleanup"
                }

                // A2. AI Names & Tags Review Screen
                AiTagsPane {
                    id: aiTagsPane
                    anchors.fill: parent
                    visible: root.activeSection === "aitags"
                    currentExplorerPath: root.currentPath
                }

                // B. Trash Screen
                TrashPane {
                    id: trashPane
                    anchors.fill: parent
                    visible: root.activeSection === "trash"
                }

                // C. Explorer SplitView: Thumbnail Grid Strip | 3D Viewport Area
                SplitView {
                    id: mainSplit
                    anchors.fill: parent
                    visible: root.activeSection !== "cleanup" && root.activeSection !== "aitags" && root.activeSection !== "trash"
                    orientation: Qt.Horizontal

                    handle: Rectangle {
                        implicitWidth: 4
                        implicitHeight: 4
                        color: SplitHandle.pressed || SplitHandle.hovered ? theme.accent : "#26262c"
                    }

                    // MIDDLE: Thumbnail Grid Strip (~270 px default -> 2 columns of 124 px cards)
                    LibraryPane {
                        id: libraryPane
                        SplitView.preferredWidth: 272
                        SplitView.minimumWidth: 256
                        SplitView.maximumWidth: Math.max(380, root.width * 0.55)
                        currentPath: root.currentPath
                        activeSection: root.activeSection
                        badgeRevision: root.badgeRevision
                        onFileSelected: function(path) {
                            root.currentPath = path
                            library.markOpened(path)
                        }
                        onClearFiltersRequested: root.clearAllFilters()
                        onRenameRequested: function(path) { root.openRenameDialog(path) }
                        onTrashRequested: function(path) { root.trashSingleFile(path) }
                        onExportStlRequested: function(path, trashSource) { root.triggerExportStl(path, trashSource) }
                        onTagWithAiRequested: function(path) { root.triggerTagWithAi(path) }
                    }

                    // RIGHT: Toolbar + 3D Viewport + Info Bar
                    Item {
                        id: viewportPaneContainer
                        SplitView.fillWidth: true
                        SplitView.minimumWidth: 320

                        readonly property bool compactToolbar: width < 640

                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 0

                            // --- Viewport Toolbar: [Wireframe] [Grid]  <spacer>  [Orca] [Layerling] [Open with ▾] [Share ▾] ---
                            Rectangle {
                                Layout.fillWidth: true
                                height: 38
                                color: "#141417"

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 6

                                    // Left group: View toggles (Wireframe & Grid); collapse to icon-only under 640 px viewport width
                                    ToolButton {
                                        flat: true
                                        checkable: true
                                        checked: viewerPane.wireframe
                                        implicitHeight: 26
                                        enabled: root.currentPath !== ""
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Toggle wireframe") + " (W)"
                                        onClicked: viewerPane.toggleWireframe()
                                        contentItem: Text {
                                            leftPadding: 8; rightPadding: 8
                                            text: viewportPaneContainer.compactToolbar ? "△" : ("△ " + qsTr("Wireframe"))
                                            font.pixelSize: 11
                                            font.bold: viewerPane.wireframe
                                            color: viewerPane.wireframe ? theme.accent : (parent.hovered ? "#dcdce2" : "#8a8a94")
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        background: Rectangle {
                                            radius: Math.min(3, theme.radius)
                                            color: viewerPane.wireframe ? "#1d1d24" : (parent.hovered ? "#1b1b22" : "transparent")
                                            border.color: viewerPane.wireframe ? "#32323d" : "transparent"
                                            border.width: 1

                                            Rectangle {
                                                anchors.left: parent.left
                                                anchors.right: parent.right
                                                anchors.bottom: parent.bottom
                                                anchors.leftMargin: 5
                                                anchors.rightMargin: 5
                                                height: 2
                                                visible: viewerPane.wireframe
                                                color: theme.accent
                                            }
                                        }
                                    }

                                    ToolButton {
                                        flat: true
                                        checkable: true
                                        checked: viewerPane.gridVisible
                                        implicitHeight: 26
                                        enabled: root.currentPath !== ""
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Toggle grid") + " (G)"
                                        onClicked: viewerPane.toggleGrid()
                                        contentItem: Text {
                                            leftPadding: 8; rightPadding: 8
                                            text: viewportPaneContainer.compactToolbar ? "#" : ("# " + qsTr("Grid"))
                                            font.pixelSize: 11
                                            font.bold: viewerPane.gridVisible
                                            color: viewerPane.gridVisible ? theme.accent : (parent.hovered ? "#dcdce2" : "#8a8a94")
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        background: Rectangle {
                                            radius: Math.min(3, theme.radius)
                                            color: viewerPane.gridVisible ? "#1d1d24" : (parent.hovered ? "#1b1b22" : "transparent")
                                            border.color: viewerPane.gridVisible ? "#32323d" : "transparent"
                                            border.width: 1

                                            Rectangle {
                                                anchors.left: parent.left
                                                anchors.right: parent.right
                                                anchors.bottom: parent.bottom
                                                anchors.leftMargin: 5
                                                anchors.rightMargin: 5
                                                height: 2
                                                visible: viewerPane.gridVisible
                                                color: theme.accent
                                            }
                                        }
                                    }

                                    // Middle spacer separates view toggles from app/share buttons
                                    Item {
                                        Layout.fillWidth: true
                                    }

                                    // Primary actions: [Orca] (filled accent) and [Layerling] (accent outline)
                                    ToolButton {
                                        flat: true
                                        implicitHeight: 26
                                        enabled: root.currentPath !== ""
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Send to OrcaSlicer") + " (O)"
                                        onClicked: launcher.send("orca", root.currentPath)
                                        contentItem: Text {
                                            leftPadding: 10; rightPadding: 10
                                            text: qsTr("Orca")
                                            font.pixelSize: 12
                                            font.bold: true
                                            color: parent.enabled ? theme.accentForeground : "#55555c"
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        background: Rectangle {
                                            radius: Math.min(3, theme.radius)
                                            color: !parent.enabled ? "#1a1a20" : theme.accent
                                            opacity: parent.hovered ? 0.9 : 1.0
                                            border.color: parent.enabled ? theme.accent : "#26262c"
                                            border.width: 1
                                        }
                                    }

                                    ToolButton {
                                        flat: true
                                        implicitHeight: 26
                                        enabled: root.currentPath !== ""
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Send to Layerling") + " (L)"
                                        onClicked: launcher.send("layerling", root.currentPath)
                                        contentItem: Text {
                                            leftPadding: 10; rightPadding: 10
                                            text: qsTr("Layerling")
                                            font.pixelSize: 12
                                            font.bold: true
                                            color: parent.enabled ? theme.accent : "#55555c"
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        background: Rectangle {
                                            radius: Math.min(3, theme.radius)
                                            color: parent.hovered ? "#22222b" : "#18181f"
                                            border.color: parent.enabled ? theme.accent : "#26262c"
                                            border.width: 1
                                        }
                                    }

                                    // Secondary actions: [Open with ▾] and [Share ▾]
                                    ToolButton {
                                        id: openWithButton
                                        flat: true
                                        implicitHeight: 26
                                        enabled: root.currentPath !== ""
                                        property var appsList: []
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Open with") + " (Shift+O)"

                                        function openMenu() {
                                            appsList = launcher.openWithApps(root.currentPath)
                                            openWithPopup.open()
                                        }

                                        onClicked: {
                                            if (openWithPopup.opened)
                                                openWithPopup.close()
                                            else
                                                openMenu()
                                        }
                                        contentItem: Text {
                                            leftPadding: 8; rightPadding: 8
                                            text: viewportPaneContainer.compactToolbar ? "▾" : (qsTr("Open with") + " ▾")
                                            font.pixelSize: 12
                                            color: parent.enabled ? (parent.hovered ? "#ffffff" : "#dcdce2") : "#55555c"
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        background: Rectangle {
                                            radius: Math.min(3, theme.radius)
                                            color: openWithPopup.opened ? "#22222b" : (parent.hovered ? "#22222b" : "#18181e")
                                            border.color: openWithPopup.opened ? theme.accent : "#26262c"
                                            border.width: 1
                                        }

                                        Popup {
                                            id: openWithPopup
                                            x: Math.min(0, openWithButton.width - width)
                                            y: openWithButton.height + 4
                                            width: 196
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
                                                    model: openWithButton.appsList
                                                    delegate: Rectangle {
                                                        Layout.fillWidth: true
                                                        height: 32
                                                        radius: Math.min(4, theme.radius)
                                                        color: appRowMouse.containsMouse ? "#282832" : "transparent"

                                                        readonly property bool hasFileIcon: modelData.icon !== undefined &&
                                                                                            String(modelData.icon).startsWith("/")

                                                        RowLayout {
                                                            anchors.fill: parent
                                                            anchors.leftMargin: 10
                                                            anchors.rightMargin: 10
                                                            spacing: 8

                                                            Image {
                                                                visible: parent.parent.hasFileIcon && status === Image.Ready
                                                                source: parent.parent.hasFileIcon ? ("file://" + modelData.icon) : ""
                                                                Layout.preferredWidth: 16
                                                                Layout.preferredHeight: 16
                                                                sourceSize: Qt.size(32, 32)
                                                                fillMode: Image.PreserveAspectFit
                                                            }

                                                            Text {
                                                                Layout.fillWidth: true
                                                                text: modelData.name ? modelData.name : modelData.id
                                                                font.pixelSize: 12
                                                                color: appRowMouse.containsMouse ? "#ffffff" : "#dcdce2"
                                                                elide: Text.ElideRight
                                                                verticalAlignment: Text.AlignVCenter
                                                            }
                                                        }

                                                        MouseArea {
                                                            id: appRowMouse
                                                            anchors.fill: parent
                                                            hoverEnabled: true
                                                            onClicked: {
                                                                openWithPopup.close()
                                                                launcher.openWith(modelData.id, root.currentPath)
                                                            }
                                                        }
                                                    }
                                                }

                                                Rectangle {
                                                    visible: openWithButton.appsList.length === 0
                                                    Layout.fillWidth: true
                                                    height: 32
                                                    color: "transparent"

                                                    Text {
                                                        anchors.fill: parent
                                                        anchors.leftMargin: 10
                                                        anchors.rightMargin: 10
                                                        verticalAlignment: Text.AlignVCenter
                                                        text: qsTr("No compatible apps found")
                                                        font.pixelSize: 12
                                                        color: "#8a8a94"
                                                        elide: Text.ElideRight
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    ToolButton {
                                        id: shareButton
                                        flat: true
                                        implicitHeight: 26
                                        enabled: root.currentPath !== ""
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Share")
                                        onClicked: {
                                            if (sharePopup.opened)
                                                sharePopup.close()
                                            else
                                                sharePopup.open()
                                        }
                                        contentItem: Text {
                                            leftPadding: 8; rightPadding: 8
                                            text: viewportPaneContainer.compactToolbar ? "⋯ ▾" : (qsTr("Share") + " ▾")
                                            font.pixelSize: 12
                                            color: parent.enabled ? (parent.hovered ? "#ffffff" : "#dcdce2") : "#55555c"
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        background: Rectangle {
                                            radius: Math.min(3, theme.radius)
                                            color: sharePopup.opened ? "#22222b" : (parent.hovered ? "#22222b" : "#18181e")
                                            border.color: sharePopup.opened ? theme.accent : "#26262c"
                                            border.width: 1
                                        }

                                        Popup {
                                            id: sharePopup
                                            x: Math.min(0, shareButton.width - width)
                                            y: shareButton.height + 4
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

                                                Repeater {
                                                    model: [
                                                        { label: qsTr("Copy path"), shortcut: "Ctrl+C", action: "copyPath" },
                                                        { label: qsTr("Copy for AI agent"), shortcut: "Ctrl+Shift+C", action: "copyAi" },
                                                        { label: qsTr("Show in folder"), shortcut: "", action: "showFolder" }
                                                    ]
                                                    delegate: Rectangle {
                                                        Layout.fillWidth: true
                                                        height: 32
                                                        radius: Math.min(4, theme.radius)
                                                        color: shareRowMouse.containsMouse ? "#282832" : "transparent"

                                                        RowLayout {
                                                            anchors.fill: parent
                                                            anchors.leftMargin: 10
                                                            anchors.rightMargin: 10
                                                            spacing: 8

                                                            Text {
                                                                Layout.fillWidth: true
                                                                text: modelData.label
                                                                font.pixelSize: 12
                                                                color: shareRowMouse.containsMouse ? "#ffffff" : "#dcdce2"
                                                                elide: Text.ElideRight
                                                                verticalAlignment: Text.AlignVCenter
                                                            }

                                                            Text {
                                                                visible: modelData.shortcut !== ""
                                                                text: modelData.shortcut
                                                                font.family: "JetBrainsMono Nerd Font"
                                                                font.pixelSize: 10
                                                                color: "#8a8a94"
                                                                verticalAlignment: Text.AlignVCenter
                                                            }
                                                        }

                                                        MouseArea {
                                                            id: shareRowMouse
                                                            anchors.fill: parent
                                                            hoverEnabled: true
                                                            onClicked: {
                                                                sharePopup.close()
                                                                if (modelData.action === "copyPath")
                                                                    root.copyPathToClipboard()
                                                                else if (modelData.action === "copyAi")
                                                                    root.copyForAiAgent()
                                                                else if (modelData.action === "showFolder")
                                                                    launcher.send("folder", root.currentPath)
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // Hairline under viewport toolbar
                            Rectangle {
                                Layout.fillWidth: true
                                height: 1
                                color: "#26262c"
                            }

                            // --- 3D Viewport ---
                            ViewerPane {
                                id: viewerPane
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                source: root.currentPath
                            }

                            // --- Bottom Info Bar + Collapsible Details Drawer ---
                            InfoPanel {
                                id: infoPane
                                Layout.fillWidth: true
                                source: root.currentPath
                                mesh: viewerPane.mesh
                                expanded: root.showInfo
                                onExpandedChanged: if (root.showInfo !== expanded) root.showInfo = expanded
                                onTagClicked: function(tag) {
                                    root.toggleQueryToken("#" + tag)
                                }
                                onToastRequested: function(msg) {
                                    root.showToast(msg, false, false)
                                }
                                onRenameRequested: function(path) {
                                    root.openRenameDialog(path)
                                }
                                onTrashRequested: function(path) {
                                    root.trashSingleFile(path)
                                }
                                onExportStlRequested: function(path, trashSource) {
                                    root.triggerExportStl(path, trashSource)
                                }
                                onTagWithAiRequested: function(path) {
                                    root.triggerTagWithAi(path)
                                }
                            }
                        }
                    }
                }

                // =============================================================
                // GENERALIZED TOAST (Copy feedback, Vault finished + Undo button, Errors)
                // Centered horizontally over the active content/viewport area, above the bottom bar.
                // =============================================================
                Rectangle {
                    id: toast
                    property string text: ""
                    property bool isError: false
                    property bool showUndoButton: false

                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottomMargin: 44
                    width: Math.min(parent.width - 32, Math.max(140, toastRow.implicitWidth + 28))
                    height: 36
                    color: "#1b1b20"
                    radius: Math.min(4, theme.radius)
                    border.color: toast.isError ? "#ef4444" : theme.accent
                    border.width: 1
                    visible: opacity > 0
                    opacity: 0
                    Behavior on opacity { NumberAnimation { duration: 160 } }

                    RowLayout {
                        id: toastRow
                        anchors.centerIn: parent
                        spacing: 12

                        Text {
                            text: toast.text
                            color: toast.isError ? "#fca5a5" : "#dcdce2"
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }

                        ToolButton {
                            visible: toast.showUndoButton && vault.undoLabel !== ""
                            flat: true
                            implicitHeight: 24
                            onClicked: {
                                toast.opacity = 0
                                vault.undo()
                            }
                            contentItem: Text {
                                leftPadding: 8; rightPadding: 8
                                text: qsTr("Undo")
                                font.pixelSize: 12
                                font.bold: true
                                color: theme.accent
                                verticalAlignment: Text.AlignVCenter
                            }
                            background: Rectangle {
                                radius: Math.min(3, theme.radius)
                                color: parent.hovered ? "#282832" : "#141417"
                                border.color: theme.accent
                                border.width: 1
                            }
                        }
                    }

                    Timer {
                        id: toastTimer
                        interval: 2500
                        repeat: false
                        triggeredOnStart: false
                        onTriggered: toast.opacity = 0
                    }

                    function open(durationMs) {
                        toastTimer.interval = durationMs ? durationMs : 2500
                        opacity = 1
                        toastTimer.restart()
                    }
                }
            }
        }
    }

    // =========================================================================
    // INLINE RENAME DIALOG (F2)
    // Pre-selects file name without the extension; Enter commits, Esc cancels.
    // =========================================================================
    Popup {
        id: renamePopup
        anchors.centerIn: Overlay.overlay
        width: Math.min(420, root.width - 40)
        padding: 16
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
                text: qsTr("Rename file")
                font.pixelSize: 14
                font.bold: true
                color: "#dcdce2"
            }

            Rectangle {
                Layout.fillWidth: true
                height: 32
                radius: Math.min(4, theme.radius)
                color: "#0e0e10"
                border.color: renameInput.activeFocus ? theme.accent : "#26262c"
                border.width: 1

                TextInput {
                    id: renameInput
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: TextInput.AlignVCenter
                    color: "#dcdce2"
                    selectionColor: theme.accent
                    selectedTextColor: theme.accentForeground
                    font.pixelSize: 13
                    clip: true
                    Keys.onReturnPressed: root.commitRename()
                    Keys.onEnterPressed: root.commitRename()
                    Keys.onEscapePressed: renamePopup.close()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Item { Layout.fillWidth: true }

                ToolButton {
                    flat: true
                    implicitHeight: 28
                    onClicked: renamePopup.close()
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
                    enabled: renameInput.text.trim() !== ""
                    onClicked: root.commitRename()
                    contentItem: Text {
                        leftPadding: 12; rightPadding: 12
                        text: qsTr("Rename")
                        font.pixelSize: 12
                        font.bold: true
                        color: parent.enabled ? theme.accentForeground : "#55555c"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: parent.enabled ? theme.accent : "#1a1a20"
                        border.color: parent.enabled ? theme.accent : "#26262c"
                        border.width: 1
                    }
                }
            }
        }
    }

    // =========================================================================
    // ADVANCED FILTER POPUP (writes directly to search query & library.sort)
    // =========================================================================
    Popup {
        id: advancedPopup
        x: Math.max(12, root.width - width - 12)
        y: 46
        width: Math.min(440, root.width - 24)
        padding: 14
        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            color: "#141417"
            border.color: "#26262c"
            border.width: 1
            radius: Math.min(6, theme.radius)
        }

        ColumnLayout {
            width: parent.width
            spacing: 12

            // Format chips (STL / 3MF / OBJ)
            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Label {
                    text: qsTr("Format")
                    font.pixelSize: 12
                    color: "#8a8a94"
                    Layout.preferredWidth: 78
                }

                Repeater {
                    model: ["stl", "3mf", "obj"]
                    delegate: ToolButton {
                        flat: true
                        implicitHeight: 24
                        readonly property bool active: {
                            searchInput.text
                            return root.hasQueryToken("ext:" + modelData)
                        }
                        onClicked: root.toggleQueryToken("ext:" + modelData)
                        contentItem: Text {
                            leftPadding: 10; rightPadding: 10
                            text: modelData.toUpperCase()
                            font.pixelSize: 11
                            font.bold: true
                            color: parent.active ? theme.accent : "#dcdce2"
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            radius: Math.min(3, theme.radius)
                            color: parent.active ? "#22222b" : (parent.hovered ? "#1e1e26" : "#0e0e10")
                            border.color: parent.active ? theme.accent : "#26262c"
                            border.width: 1
                        }
                    }
                }
                Item { Layout.fillWidth: true }
            }

            // Size range (mm)
            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Label {
                    text: qsTr("Size (mm)")
                    font.pixelSize: 12
                    color: "#8a8a94"
                    Layout.preferredWidth: 78
                }

                Rectangle {
                    width: 84; height: 26
                    radius: Math.min(3, theme.radius)
                    color: "#0e0e10"
                    border.color: minSizeField.activeFocus ? theme.accent : "#26262c"
                    TextInput {
                        id: minSizeField
                        anchors.fill: parent
                        anchors.leftMargin: 8; anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        color: "#dcdce2"
                        font.pixelSize: 12
                        onTextEdited: root.setRangeToken("size", ">", text)
                        Text {
                            anchors.fill: parent
                            verticalAlignment: Text.AlignVCenter
                            visible: minSizeField.text === ""
                            text: qsTr("Min")
                            color: "#686872"
                            font.pixelSize: 11
                        }
                    }
                }

                Text { text: "–"; color: "#8a8a94"; font.pixelSize: 12 }

                Rectangle {
                    width: 84; height: 26
                    radius: Math.min(3, theme.radius)
                    color: "#0e0e10"
                    border.color: maxSizeField.activeFocus ? theme.accent : "#26262c"
                    TextInput {
                        id: maxSizeField
                        anchors.fill: parent
                        anchors.leftMargin: 8; anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        color: "#dcdce2"
                        font.pixelSize: 12
                        onTextEdited: root.setRangeToken("size", "<", text)
                        Text {
                            anchors.fill: parent
                            verticalAlignment: Text.AlignVCenter
                            visible: maxSizeField.text === ""
                            text: qsTr("Max")
                            color: "#686872"
                            font.pixelSize: 11
                        }
                    }
                }
                Item { Layout.fillWidth: true }
            }

            // Triangle range
            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Label {
                    text: qsTr("Triangles")
                    font.pixelSize: 12
                    color: "#8a8a94"
                    Layout.preferredWidth: 78
                }

                Rectangle {
                    width: 84; height: 26
                    radius: Math.min(3, theme.radius)
                    color: "#0e0e10"
                    border.color: minTriField.activeFocus ? theme.accent : "#26262c"
                    TextInput {
                        id: minTriField
                        anchors.fill: parent
                        anchors.leftMargin: 8; anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        color: "#dcdce2"
                        font.pixelSize: 12
                        onTextEdited: root.setRangeToken("tri", ">", text)
                        Text {
                            anchors.fill: parent
                            verticalAlignment: Text.AlignVCenter
                            visible: minTriField.text === ""
                            text: qsTr("Min (e.g. 10k)")
                            color: "#686872"
                            font.pixelSize: 11
                        }
                    }
                }

                Text { text: "–"; color: "#8a8a94"; font.pixelSize: 12 }

                Rectangle {
                    width: 84; height: 26
                    radius: Math.min(3, theme.radius)
                    color: "#0e0e10"
                    border.color: maxTriField.activeFocus ? theme.accent : "#26262c"
                    TextInput {
                        id: maxTriField
                        anchors.fill: parent
                        anchors.leftMargin: 8; anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        color: "#dcdce2"
                        font.pixelSize: 12
                        onTextEdited: root.setRangeToken("tri", "<", text)
                        Text {
                            anchors.fill: parent
                            verticalAlignment: Text.AlignVCenter
                            visible: maxTriField.text === ""
                            text: qsTr("Max (e.g. 200k)")
                            color: "#686872"
                            font.pixelSize: 11
                        }
                    }
                }
                Item { Layout.fillWidth: true }
            }

            // Flags: Favorites / Duplicates / Has problems / AI-tagged / Not AI-tagged
            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Label {
                    text: qsTr("Filter")
                    font.pixelSize: 12
                    color: "#8a8a94"
                    Layout.preferredWidth: 78
                    Layout.alignment: Qt.AlignTop
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: 6

                    Repeater {
                        model: [
                            { token: "is:fav", label: qsTr("Favorites") },
                            { token: "is:dup", label: qsTr("Duplicates") },
                            { token: "is:broken", label: qsTr("Has problems") },
                            { token: "is:ai", label: qsTr("AI-tagged") },
                            { token: "-is:ai", label: qsTr("Not AI-tagged") }
                        ]
                        delegate: ToolButton {
                            flat: true
                            implicitHeight: 24
                            readonly property bool active: {
                                searchInput.text
                                return root.hasQueryToken(modelData.token)
                            }
                            onClicked: root.toggleQueryToken(modelData.token)
                            contentItem: Text {
                                leftPadding: 8; rightPadding: 8
                                text: modelData.label
                                font.pixelSize: 11
                                color: parent.active ? theme.accent : "#dcdce2"
                                verticalAlignment: Text.AlignVCenter
                            }
                            background: Rectangle {
                                radius: Math.min(3, theme.radius)
                                color: parent.active ? "#22222b" : (parent.hovered ? "#1e1e26" : "#0e0e10")
                                border.color: parent.active ? theme.accent : "#26262c"
                                border.width: 1
                            }
                        }
                    }
                }
            }

            // Sort order (name / newest / size / triangles)
            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Label {
                    text: qsTr("Sort by")
                    font.pixelSize: 12
                    color: "#8a8a94"
                    Layout.preferredWidth: 78
                }

                Repeater {
                    model: [
                        { key: "name", label: qsTr("Name") },
                        { key: "-modified", label: qsTr("Newest") },
                        { key: "-size", label: qsTr("Size") },
                        { key: "-triangles", label: qsTr("Triangles") }
                    ]
                    delegate: ToolButton {
                        flat: true
                        implicitHeight: 24
                        readonly property bool active: library.sort === modelData.key
                        onClicked: library.sort = modelData.key
                        contentItem: Text {
                            leftPadding: 8; rightPadding: 8
                            text: modelData.label
                            font.pixelSize: 11
                            color: parent.active ? theme.accent : "#dcdce2"
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            radius: Math.min(3, theme.radius)
                            color: parent.active ? "#22222b" : (parent.hovered ? "#1e1e26" : "#0e0e10")
                            border.color: parent.active ? theme.accent : "#26262c"
                            border.width: 1
                        }
                    }
                }
                Item { Layout.fillWidth: true }
            }

            // Tag picker (library.topTags(30))
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6

                Label {
                    text: qsTr("Top tags")
                    font.pixelSize: 12
                    color: "#8a8a94"
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: 5

                    Repeater {
                        model: {
                            root.badgeRevision
                            return library.topTags(30)
                        }
                        delegate: Rectangle {
                            height: 22
                            width: popTagLabel.implicitWidth + 12
                            radius: Math.min(3, theme.radius)
                            readonly property bool active: {
                                searchInput.text
                                return root.hasQueryToken("#" + modelData.tag)
                            }
                            color: active ? "#22222b" : (popTagMouse.containsMouse ? "#1e1e26" : "#0e0e10")
                            border.color: active ? theme.accent : "#26262c"
                            border.width: 1

                            Text {
                                id: popTagLabel
                                anchors.centerIn: parent
                                text: "#" + modelData.tag
                                font.pixelSize: 11
                                color: parent.active ? theme.accent : "#dcdce2"
                            }

                            MouseArea {
                                id: popTagMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: root.toggleQueryToken("#" + modelData.tag)
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: "#26262c"
            }

            // Clear button
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }

                ToolButton {
                    flat: true
                    implicitHeight: 26
                    text: qsTr("Clear")
                    onClicked: {
                        minSizeField.text = ""
                        maxSizeField.text = ""
                        minTriField.text = ""
                        maxTriField.text = ""
                        root.clearAllFilters()
                    }
                    contentItem: Text {
                        leftPadding: 12; rightPadding: 12
                        text: parent.text
                        font.pixelSize: 12
                        color: theme.accent
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(3, theme.radius)
                        color: parent.hovered ? "#22222b" : "#0e0e10"
                        border.color: theme.accent
                        border.width: 1
                    }
                }
            }
        }
    }

    // --- Drag and drop: open any mesh file dropped onto the window ---
    DropArea {
        anchors.fill: parent
        onDropped: function (drop) {
            if (drop.urls && drop.urls.length > 0) {
                const url = drop.urls[0]
                const path = url.toString().startsWith("file://")
                    ? decodeURIComponent(url.toString().replace(/^file:\/\//, ""))
                    : url.toString()
                if (path !== "") {
                    if (root.activeSection === "cleanup" || root.activeSection === "aitags" || root.activeSection === "trash")
                        root.selectSection("all")
                    root.currentPath = path
                    library.markOpened(path)
                }
            }
        }
    }

    // --- Help overlay ---
    HelpOverlay {
        id: helpOverlay
        anchors.fill: parent
        visible: root.showHelp
        onClosed: root.showHelp = false
    }

    // --- Startup: open the file passed on the command line or select the first library item ---
    Component.onCompleted: function () {
        if (initialFile) {
            root.currentPath = initialFile
            library.markOpened(initialFile)
        } else if (library.count > 0) {
            const first = library.get(0)
            if (first && first.path)
                root.currentPath = first.path
        }
        libraryPane.syncCurrentPath()
    }

    // --- Toast for launcher failures ---
    Connections {
        target: launcher
        function onFailed(message) {
            root.showToast(message, true, false)
        }
    }
}
