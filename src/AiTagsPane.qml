// AiTagsPane.qml — Phase 3 AI names & tags review screen.
// Replaces the grid + viewer area when sidebar "AI tags" is active.
// 1. No key (!tagger.hasKey): setup card to paste NVIDIA API key (nvapi-...),
//    password field + [Save] -> tagger.setApiKey, link to build.nvidia.com,
//    and privacy note ("Thumbnails and file names are sent to NVIDIA.").
// 2. With key: header with [Tag N untagged] (or "All files tagged" when 0),
//    [Tag selected] when a file is selected in the Explorer, and a settings menu with "Remove key".
//    While tagger.running: progress bar + tagger.status + [Cancel].
// 3. Review list (tagger.suggestions):
//    - When canRename is true: "currentName → [editable name] .ext" (with any " xN" / ".ext" suffix shown
//      as a muted suffix inside the right edge of the editor, no duplicate parenthesised label).
//    - When !canRename: currentName + muted chip "Tags only" + renameNote (or "Outside your library —
//      MeshVault only tags it") as a muted note/tooltip.
//    - Category is always editable; Project field and "Moves to Category/Project/" hint are shown
//      only when `willMove` is true.
//    - Editable tag chips (remove ×, add field -> tagger.edit(row, "tags", list)),
//      confidence dot/percent (low < 0.5 = amber), error rows in red.
//    Clicking a row previews the model in a compact ViewerPane on the right.
// 4. Footer: Select all / Select none, [Apply N] -> confirmation popup -> tagger.apply().
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: root
    color: "#0e0e10"

    property string currentExplorerPath: ""
    property string previewPath: ""

    readonly property var suggestionsList: tagger.suggestions ? tagger.suggestions : []

    readonly property int acceptedCount: {
        const list = root.suggestionsList
        var c = 0
        for (var i = 0; i < list.length; ++i) {
            if (list[i].accepted && (!list[i].error || list[i].error === ""))
                c++
        }
        return c
    }

    readonly property bool anyEditing: keyInput.activeFocus

    function baseName(path) {
        if (!path) return ""
        const trimmed = path.endsWith("/") ? path.slice(0, -1) : path
        return trimmed.substring(trimmed.lastIndexOf("/") + 1)
    }

    // Extract the suffix portion (e.g. ".stl" or " x3.stl" or " (2).stl") that targetName adds after the clean name.
    function targetSuffix(item) {
        if (!item) return ""
        const tName = item.targetName ? String(item.targetName) : ""
        const cName = item.name ? String(item.name) : ""
        if (tName !== "" && cName !== "" && tName.toLowerCase().startsWith(cName.toLowerCase()))
            return tName.substring(cName.length)
        const cur = item.currentName ? String(item.currentName) : baseName(item.path)
        const dot = cur.lastIndexOf(".")
        return dot >= 0 ? cur.substring(dot) : ""
    }

    function mergedCategories(suggestedCat) {
        const base = library.categories ? library.categories : []
        var out = []
        const defaults = ["Miniatures", "Mechanical", "Test Prints", "Art", "Props", "Toys", "Printer Upgrades", "Unsorted"]
        for (var i = 0; i < base.length; ++i) {
            if (base[i] && out.indexOf(base[i]) < 0)
                out.push(base[i])
        }
        for (var j = 0; j < defaults.length; ++j) {
            if (out.indexOf(defaults[j]) < 0)
                out.push(defaults[j])
        }
        if (suggestedCat && out.indexOf(suggestedCat) < 0)
            out.unshift(suggestedCat)
        return out
    }

    Connections {
        target: tagger
        function onSuggestionsChanged() {
            const list = root.suggestionsList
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

    // =========================================================================
    // A. NO API KEY STATE (!tagger.hasKey): Setup Card
    // =========================================================================
    Item {
        anchors.fill: parent
        visible: !tagger.hasKey

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width - 40, 480)
            height: setupCol.implicitHeight + 48
            radius: Math.min(6, theme.radius)
            color: "#141417"
            border.color: "#26262c"
            border.width: 1

            ColumnLayout {
                id: setupCol
                anchors.fill: parent
                anchors.margins: 24
                spacing: 14

                RowLayout {
                    spacing: 10
                    Text {
                        text: "✦"
                        font.pixelSize: 18
                        color: theme.accent
                    }
                    Text {
                        text: qsTr("AI names & tags")
                        font.pixelSize: 16
                        font.bold: true
                        color: "#dcdce2"
                    }
                }

                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("MeshVault uses NVIDIA's vision model to name and tag your files. Paste your NVIDIA API key (nvapi-…).")
                    font.pixelSize: 13
                    color: "#dcdce2"
                    lineHeight: 1.25
                }

                // Password-mode API key input + [Save]
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Rectangle {
                        Layout.fillWidth: true
                        height: 34
                        radius: Math.min(4, theme.radius)
                        color: "#0e0e10"
                        border.color: keyInput.activeFocus ? theme.accent : "#26262c"
                        border.width: 1

                        TextInput {
                            id: keyInput
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            verticalAlignment: TextInput.AlignVCenter
                            echoMode: TextInput.Password
                            color: "#dcdce2"
                            selectionColor: theme.accent
                            selectedTextColor: theme.accentForeground
                            font.pixelSize: 13
                            clip: true
                            Keys.onReturnPressed: {
                                if (keyInput.text.trim() !== "") {
                                    tagger.setApiKey(keyInput.text.trim())
                                    keyInput.text = ""
                                }
                            }
                            Keys.onEnterPressed: {
                                if (keyInput.text.trim() !== "") {
                                    tagger.setApiKey(keyInput.text.trim())
                                    keyInput.text = ""
                                }
                            }

                            Text {
                                anchors.fill: parent
                                verticalAlignment: Text.AlignVCenter
                                visible: keyInput.text === ""
                                text: "nvapi-…"
                                color: "#686872"
                                font.pixelSize: 12
                            }
                        }
                    }

                    ToolButton {
                        flat: true
                        implicitHeight: 34
                        enabled: keyInput.text.trim() !== ""
                        onClicked: {
                            tagger.setApiKey(keyInput.text.trim())
                            keyInput.text = ""
                        }
                        contentItem: Text {
                            leftPadding: 14; rightPadding: 14
                            text: qsTr("Save")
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

                // External link to build.nvidia.com
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Text {
                        text: qsTr("Get a key at build.nvidia.com") + " ↗"
                        font.pixelSize: 12
                        color: linkMouse.containsMouse ? "#ffffff" : theme.accent
                        font.underline: linkMouse.containsMouse

                        MouseArea {
                            id: linkMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: Qt.openUrlExternally("https://build.nvidia.com")
                        }
                    }

                    Item { Layout.fillWidth: true }
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 1
                    color: "#26262c"
                }

                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("Thumbnails and file names are sent to NVIDIA.")
                    font.pixelSize: 11
                    color: "#8a8a94"
                }
            }
        }
    }

    // =========================================================================
    // B. HAS API KEY STATE (tagger.hasKey): Header + Progress + Review List + Footer
    // =========================================================================
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: tagger.hasKey

        // --- Header bar ---
        Rectangle {
            Layout.fillWidth: true
            height: 44
            color: "#141417"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 8

                Text {
                    text: "✦ " + qsTr("AI names & tags")
                    font.pixelSize: 14
                    font.bold: true
                    color: "#dcdce2"
                }

                Item { Layout.fillWidth: true }

                // [Tag selected] (when a file is selected in the Explorer)
                ToolButton {
                    flat: true
                    implicitHeight: 28
                    visible: root.currentExplorerPath !== ""
                    enabled: !tagger.running && !vault.busy
                    ToolTip.visible: hovered
                    ToolTip.text: root.baseName(root.currentExplorerPath)
                    onClicked: tagger.tagPaths([root.currentExplorerPath])
                    contentItem: Text {
                        leftPadding: 10; rightPadding: 10
                        text: qsTr("Tag selected")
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

                // [Tag N untagged] (or "All files tagged" when 0)
                ToolButton {
                    flat: true
                    implicitHeight: 28
                    enabled: !tagger.running && !vault.busy && tagger.untaggedCount > 0
                    onClicked: tagger.tagUntagged()
                    contentItem: Text {
                        leftPadding: 12; rightPadding: 12
                        text: {
                            translator.language
                            if (tagger.untaggedCount <= 0)
                                return qsTr("All files tagged")
                            return qsTr("Tag %n untagged", "", tagger.untaggedCount)
                        }
                        font.pixelSize: 12
                        font.bold: tagger.untaggedCount > 0
                        color: parent.enabled ? theme.accentForeground : "#686872"
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: parent.enabled ? theme.accent : "#18181e"
                        opacity: parent.hovered ? 0.92 : 1.0
                        border.color: parent.enabled ? theme.accent : "#26262c"
                        border.width: 1
                    }
                }

                // Settings / key menu button [⚙ ▾]
                ToolButton {
                    id: aiSettingsBtn
                    flat: true
                    implicitHeight: 28
                    onClicked: {
                        if (aiSettingsPopup.opened)
                            aiSettingsPopup.close()
                        else
                            aiSettingsPopup.open()
                    }
                    contentItem: Text {
                        leftPadding: 8; rightPadding: 8
                        text: "⚙ ▾"
                        font.pixelSize: 12
                        color: aiSettingsPopup.opened ? theme.accent : (parent.hovered ? "#ffffff" : "#8a8a94")
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: aiSettingsPopup.opened ? "#22222b" : (parent.hovered ? "#22222b" : "#18181e")
                        border.color: aiSettingsPopup.opened ? theme.accent : "#26262c"
                        border.width: 1
                    }

                    Popup {
                        id: aiSettingsPopup
                        x: Math.min(0, aiSettingsBtn.width - width)
                        y: aiSettingsBtn.height + 4
                        width: 210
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

                            Rectangle {
                                Layout.fillWidth: true
                                height: 26
                                color: "transparent"
                                Text {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    verticalAlignment: Text.AlignVCenter
                                    text: tagger.model
                                    font.pixelSize: 10
                                    color: "#8a8a94"
                                    elide: Text.ElideMiddle
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 1
                                color: "#26262c"
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 30
                                radius: Math.min(4, theme.radius)
                                visible: root.suggestionsList.length > 0
                                color: clearSugMouse.containsMouse ? "#282832" : "transparent"

                                Text {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    verticalAlignment: Text.AlignVCenter
                                    text: qsTr("Clear suggestions")
                                    font.pixelSize: 12
                                    color: clearSugMouse.containsMouse ? "#ffffff" : "#dcdce2"
                                }

                                MouseArea {
                                    id: clearSugMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: {
                                        aiSettingsPopup.close()
                                        tagger.clearSuggestions()
                                    }
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 30
                                radius: Math.min(4, theme.radius)
                                color: removeKeyMouse.containsMouse ? "#282832" : "transparent"

                                Text {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    verticalAlignment: Text.AlignVCenter
                                    text: qsTr("Remove key")
                                    font.pixelSize: 12
                                    color: removeKeyMouse.containsMouse ? "#fca5a5" : "#ef4444"
                                }

                                MouseArea {
                                    id: removeKeyMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: {
                                        aiSettingsPopup.close()
                                        tagger.setApiKey("")
                                    }
                                }
                            }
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

        // --- Running progress bar (visible while tagger.running) ---
        Rectangle {
            Layout.fillWidth: true
            height: 30
            visible: tagger.running
            color: "#18181f"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 10

                BusyIndicator {
                    Layout.preferredWidth: 16
                    Layout.preferredHeight: 16
                    running: tagger.running
                }

                Text {
                    text: tagger.status !== "" ? tagger.status : qsTr("Tagging with AI…")
                    font.pixelSize: 11
                    color: "#dcdce2"
                    elide: Text.ElideRight
                }

                Text {
                    visible: tagger.total > 0
                    text: qsTr("%1 / %2").arg(tagger.progress).arg(tagger.total)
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
                        width: tagger.total > 0
                            ? Math.max(8, parent.width * (tagger.progress / Math.max(1, tagger.total)))
                            : parent.width * 0.35
                    }
                }

                ToolButton {
                    flat: true
                    implicitHeight: 22
                    onClicked: tagger.cancel()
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

        // --- Body: Split between Suggestions Review List and Compact 3D Preview ---
        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal

            handle: Rectangle {
                implicitWidth: 4
                implicitHeight: 4
                color: SplitHandle.pressed || SplitHandle.hovered ? theme.accent : "#26262c"
            }

            // LEFT: Review list of AI suggestions
            Rectangle {
                SplitView.fillWidth: true
                SplitView.minimumWidth: 380
                color: "#111114"

                // Empty state when no suggestions are queued yet
                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 32, 340)
                    spacing: 10
                    visible: root.suggestionsList.length === 0

                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: "✦"
                        font.pixelSize: 26
                        color: tagger.running ? theme.accent : "#8a8a94"
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: tagger.running
                            ? qsTr("Analyzing models with NVIDIA vision…")
                            : qsTr("No AI suggestions to review")
                        font.pixelSize: 14
                        font.bold: true
                        color: "#dcdce2"
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        visible: !tagger.running
                        text: qsTr("Click \"Tag untagged\" above or right-click any model in the library and choose \"Tag with AI\".")
                        font.pixelSize: 12
                        color: "#8a8a94"
                    }
                }

                ListView {
                    id: reviewList
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 8
                    clip: true
                    visible: root.suggestionsList.length > 0
                    model: root.suggestionsList
                    boundsBehavior: Flickable.StopAtBounds

                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                    delegate: Rectangle {
                        id: suggestionCard
                        width: reviewList.width
                        implicitHeight: cardCol.implicitHeight + 16
                        radius: Math.min(4, theme.radius)

                        readonly property bool hasError: modelData.error !== undefined && modelData.error !== ""
                        readonly property bool isCurrent: root.previewPath === modelData.path
                        readonly property double conf: modelData.confidence !== undefined ? Number(modelData.confidence) : 0
                        readonly property bool lowConf: !hasError && conf < 0.5
                        readonly property bool rowCanRename: modelData.canRename !== undefined
                            ? Boolean(modelData.canRename)
                            : (modelData.path ? vault.canModify(modelData.path) : false)
                        readonly property string rowRenameNote: (modelData.renameNote !== undefined && modelData.renameNote !== "")
                            ? String(modelData.renameNote)
                            : (!rowCanRename ? qsTr("Outside your library — MeshVault only tags it") : "")
                        readonly property string extSuffix: root.targetSuffix(modelData)

                        color: hasError ? "#221416" : (isCurrent ? "#1d1d26" : "#141417")
                        border.color: hasError ? "#ef4444" : (isCurrent ? theme.accent : "#26262c")
                        border.width: isCurrent ? 1.5 : 1

                        ColumnLayout {
                            id: cardCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 8
                            spacing: 6

                            // Top row: checkbox, thumbnail, and name/category/tags column
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10

                                // Accepted checkbox
                                Rectangle {
                                    width: 16; height: 16
                                    radius: Math.min(3, theme.radius)
                                    enabled: !suggestionCard.hasError
                                    opacity: suggestionCard.hasError ? 0.4 : 1.0
                                    color: (modelData.accepted && !suggestionCard.hasError) ? theme.accent : "#0e0e10"
                                    border.color: (modelData.accepted && !suggestionCard.hasError) ? theme.accent : "#55555c"
                                    border.width: 1

                                    Text {
                                        anchors.centerIn: parent
                                        visible: Boolean(modelData.accepted) && !suggestionCard.hasError
                                        text: "✓"
                                        font.pixelSize: 11
                                        font.bold: true
                                        color: theme.accentForeground
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: !suggestionCard.hasError && !vault.busy
                                        onClicked: tagger.setAccepted(index, !modelData.accepted)
                                    }
                                }

                                // Thumbnail
                                Rectangle {
                                    width: 44; height: 44
                                    radius: Math.min(3, theme.radius)
                                    color: "#0e0e10"
                                    border.color: "#26262c"
                                    border.width: 1
                                    clip: true

                                    Text {
                                        anchors.centerIn: parent
                                        visible: sugThumb.status !== Image.Ready
                                        text: "3D"
                                        font.family: "JetBrainsMono Nerd Font"
                                        font.pixelSize: 10
                                        color: "#55555c"
                                    }

                                    Image {
                                        id: sugThumb
                                        anchors.fill: parent
                                        anchors.margins: 2
                                        source: modelData.path ? ("image://thumbs/" + encodeURIComponent(modelData.path)) : ""
                                        sourceSize: Qt.size(256, 256)
                                        asynchronous: true
                                        cache: true
                                        fillMode: Image.PreserveAspectFit
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: root.previewPath = modelData.path
                                    }
                                }

                                // Name & Category/Tags column
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6

                                        // Current file name
                                        Text {
                                            text: modelData.currentName ? modelData.currentName : root.baseName(modelData.path)
                                            font.pixelSize: 12
                                            font.bold: !suggestionCard.rowCanRename
                                            color: suggestionCard.rowCanRename ? "#8a8a94" : "#dcdce2"
                                            elide: Text.ElideMiddle
                                            Layout.maximumWidth: suggestionCard.rowCanRename
                                                ? Math.max(120, suggestionCard.width * 0.34)
                                                : Math.max(180, suggestionCard.width * 0.45)

                                            MouseArea {
                                                anchors.fill: parent
                                                onClicked: root.previewPath = modelData.path
                                            }
                                        }

                                        // --- CASE 1: canRename is true -> "→ [editable clean name | .ext]" ---
                                        Text {
                                            visible: !suggestionCard.hasError && suggestionCard.rowCanRename
                                            text: "→"
                                            font.pixelSize: 12
                                            color: theme.accent
                                        }

                                        Rectangle {
                                            visible: !suggestionCard.hasError && suggestionCard.rowCanRename
                                            Layout.fillWidth: true
                                            height: 24
                                            radius: Math.min(3, theme.radius)
                                            color: "#0e0e10"
                                            border.color: nameEditInput.activeFocus ? theme.accent : "#26262c"
                                            border.width: 1

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 6
                                                anchors.rightMargin: 8
                                                spacing: 2

                                                TextInput {
                                                    id: nameEditInput
                                                    Layout.fillWidth: true
                                                    Layout.fillHeight: true
                                                    verticalAlignment: TextInput.AlignVCenter
                                                    text: modelData.name ? modelData.name : ""
                                                    color: "#dcdce2"
                                                    selectionColor: theme.accent
                                                    selectedTextColor: theme.accentForeground
                                                    font.pixelSize: 12
                                                    font.bold: true
                                                    clip: true
                                                    onEditingFinished: {
                                                        if (text.trim() !== "" && text.trim() !== modelData.name)
                                                            tagger.edit(index, "name", text.trim())
                                                    }
                                                }

                                                // Muted extension/copies suffix inside the right edge of the editor
                                                Text {
                                                    visible: suggestionCard.extSuffix !== ""
                                                    text: suggestionCard.extSuffix
                                                    font.pixelSize: 11
                                                    color: "#8a8a94"
                                                    verticalAlignment: Text.AlignVCenter
                                                }
                                            }
                                        }

                                        // --- CASE 2: !canRename -> muted chip "Tags only" + renameNote ---
                                        Rectangle {
                                            visible: !suggestionCard.hasError && !suggestionCard.rowCanRename
                                            height: 20
                                            width: tagsOnlyText.implicitWidth + 12
                                            radius: Math.min(3, theme.radius)
                                            color: "#1c1c22"
                                            border.color: "#2c2c34"
                                            border.width: 1

                                            Text {
                                                id: tagsOnlyText
                                                anchors.centerIn: parent
                                                text: qsTr("Tags only")
                                                font.pixelSize: 10
                                                font.bold: true
                                                color: "#8a8a94"
                                            }

                                            HoverHandler { id: tagsOnlyHover }
                                            ToolTip.visible: tagsOnlyHover.hovered && suggestionCard.rowRenameNote !== ""
                                            ToolTip.text: suggestionCard.rowRenameNote
                                        }

                                        Text {
                                            visible: !suggestionCard.hasError && !suggestionCard.rowCanRename
                                            Layout.fillWidth: true
                                            text: suggestionCard.rowRenameNote
                                            font.pixelSize: 11
                                            color: "#8a8a94"
                                            elide: Text.ElideRight

                                            HoverHandler { id: noteHover }
                                            ToolTip.visible: noteHover.hovered && suggestionCard.rowRenameNote !== ""
                                            ToolTip.text: suggestionCard.rowRenameNote
                                        }

                                        // Confidence dot + percentage
                                        Rectangle {
                                            visible: !suggestionCard.hasError
                                            height: 20
                                            width: confRow.implicitWidth + 10
                                            radius: Math.min(3, theme.radius)
                                            color: suggestionCard.lowConf ? "#291c14" : "#18181f"
                                            border.color: suggestionCard.lowConf ? "#f59e0b" : "#26262c"
                                            border.width: 1

                                            Row {
                                                id: confRow
                                                anchors.centerIn: parent
                                                spacing: 4

                                                Rectangle {
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    width: 6; height: 6; radius: 3
                                                    color: suggestionCard.lowConf ? "#f59e0b" : "#4ade80"
                                                }

                                                Text {
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    text: Math.round(suggestionCard.conf * 100) + "%"
                                                    font.pixelSize: 10
                                                    color: suggestionCard.lowConf ? "#f59e0b" : "#8a8a94"
                                                }
                                            }
                                        }
                                    }

                                    // Error message row (in red)
                                    Text {
                                        visible: suggestionCard.hasError
                                        Layout.fillWidth: true
                                        text: modelData.error ? modelData.error : ""
                                        font.pixelSize: 12
                                        color: "#ef4444"
                                        wrapMode: Text.Wrap
                                    }

                                    // Category (always editable); Project field + "Moves to Category/Project/" shown ONLY when willMove is true
                                    RowLayout {
                                        visible: !suggestionCard.hasError
                                        Layout.fillWidth: true
                                        spacing: 8

                                        Text {
                                            text: qsTr("Category")
                                            font.pixelSize: 11
                                            color: "#8a8a94"
                                        }

                                        // Editable Category selector (text input + dropdown arrow popup)
                                        Rectangle {
                                            width: 152
                                            height: 24
                                            radius: Math.min(3, theme.radius)
                                            color: "#0e0e10"
                                            border.color: catEditInput.activeFocus || catMenuPopup.opened ? theme.accent : "#26262c"
                                            border.width: 1

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 6
                                                anchors.rightMargin: 4
                                                spacing: 2

                                                TextInput {
                                                    id: catEditInput
                                                    Layout.fillWidth: true
                                                    Layout.fillHeight: true
                                                    verticalAlignment: TextInput.AlignVCenter
                                                    text: modelData.category ? modelData.category : ""
                                                    color: "#dcdce2"
                                                    selectionColor: theme.accent
                                                    selectedTextColor: theme.accentForeground
                                                    font.pixelSize: 11
                                                    clip: true
                                                    onEditingFinished: {
                                                        if (text.trim() !== "" && text.trim() !== modelData.category)
                                                            tagger.edit(index, "category", text.trim())
                                                    }
                                                }

                                                ToolButton {
                                                    flat: true
                                                    implicitWidth: 18
                                                    implicitHeight: 18
                                                    onClicked: {
                                                        if (catMenuPopup.opened)
                                                            catMenuPopup.close()
                                                        else
                                                            catMenuPopup.open()
                                                    }
                                                    contentItem: Text {
                                                        text: "▾"
                                                        font.pixelSize: 10
                                                        color: "#8a8a94"
                                                        horizontalAlignment: Text.AlignHCenter
                                                        verticalAlignment: Text.AlignVCenter
                                                    }
                                                    background: Rectangle { color: "transparent" }
                                                }
                                            }

                                            Popup {
                                                id: catMenuPopup
                                                y: parent.height + 2
                                                width: 168
                                                padding: 4
                                                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

                                                background: Rectangle {
                                                    color: "#1b1b20"
                                                    border.color: "#2c2c34"
                                                    border.width: 1
                                                    radius: Math.min(4, theme.radius)
                                                }

                                                contentItem: ColumnLayout {
                                                    spacing: 1
                                                    Repeater {
                                                        model: root.mergedCategories(modelData.category)
                                                        delegate: Rectangle {
                                                            Layout.fillWidth: true
                                                            height: 24
                                                            radius: Math.min(3, theme.radius)
                                                            color: catOptMouse.containsMouse ? "#282832" : "transparent"

                                                            Text {
                                                                anchors.fill: parent
                                                                anchors.leftMargin: 8
                                                                anchors.rightMargin: 8
                                                                verticalAlignment: Text.AlignVCenter
                                                                text: modelData
                                                                font.pixelSize: 11
                                                                color: catOptMouse.containsMouse ? "#ffffff" : "#dcdce2"
                                                                elide: Text.ElideRight
                                                            }

                                                            MouseArea {
                                                                id: catOptMouse
                                                                anchors.fill: parent
                                                                hoverEnabled: true
                                                                onClicked: {
                                                                    catMenuPopup.close()
                                                                    tagger.edit(index, "category", modelData)
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        // Project field + "Moves to Category/Project/" hint ONLY when willMove is true
                                        Text {
                                            visible: Boolean(modelData.willMove)
                                            text: qsTr("Project")
                                            font.pixelSize: 11
                                            color: "#8a8a94"
                                        }

                                        Rectangle {
                                            visible: Boolean(modelData.willMove)
                                            width: 146
                                            height: 24
                                            radius: Math.min(3, theme.radius)
                                            color: "#0e0e10"
                                            border.color: projEditInput.activeFocus ? theme.accent : "#26262c"
                                            border.width: 1

                                            TextInput {
                                                id: projEditInput
                                                anchors.fill: parent
                                                anchors.leftMargin: 6
                                                anchors.rightMargin: 6
                                                verticalAlignment: TextInput.AlignVCenter
                                                text: modelData.project ? modelData.project : ""
                                                color: "#dcdce2"
                                                selectionColor: theme.accent
                                                selectedTextColor: theme.accentForeground
                                                font.pixelSize: 11
                                                clip: true
                                                onEditingFinished: {
                                                    if (text.trim() !== modelData.project)
                                                        tagger.edit(index, "project", text.trim())
                                                }
                                            }
                                        }

                                        Text {
                                            visible: Boolean(modelData.willMove)
                                            Layout.fillWidth: true
                                            text: qsTr("Moves to %1/%2/")
                                                  .arg(modelData.category ? modelData.category : "")
                                                  .arg(modelData.project ? modelData.project : "")
                                            font.pixelSize: 11
                                            color: theme.accent
                                            elide: Text.ElideMiddle
                                        }

                                        Item {
                                            visible: !Boolean(modelData.willMove)
                                            Layout.fillWidth: true
                                        }
                                    }

                                    // Tag chips (with remove × and inline "+ tag" add field)
                                    Flow {
                                        visible: !suggestionCard.hasError
                                        Layout.fillWidth: true
                                        spacing: 5

                                        Repeater {
                                            model: modelData.tags ? modelData.tags : []
                                            delegate: Rectangle {
                                                height: 20
                                                width: chipRow.implicitWidth + 12
                                                radius: Math.min(3, theme.radius)
                                                color: "#1c1c22"
                                                border.color: "#26262c"
                                                border.width: 1

                                                Row {
                                                    id: chipRow
                                                    anchors.centerIn: parent
                                                    spacing: 4

                                                    Text {
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: "#" + modelData
                                                        font.pixelSize: 11
                                                        color: "#dcdce2"
                                                    }

                                                    Text {
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: "×"
                                                        font.pixelSize: 12
                                                        color: removeTagMouse.containsMouse ? "#ef4444" : "#8a8a94"

                                                        MouseArea {
                                                            id: removeTagMouse
                                                            anchors.fill: parent
                                                            anchors.margins: -3
                                                            hoverEnabled: true
                                                            onClicked: {
                                                                var currentTags = (suggestionCard.rowTags()).slice()
                                                                const pos = currentTags.indexOf(modelData)
                                                                if (pos >= 0) {
                                                                    currentTags.splice(pos, 1)
                                                                    tagger.edit(suggestionCard.rowIndex, "tags", currentTags)
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        // Small inline field to add a tag
                                        Rectangle {
                                            height: 20
                                            width: Math.max(64, addTagInput.implicitWidth + 16)
                                            radius: Math.min(3, theme.radius)
                                            color: "#0e0e10"
                                            border.color: addTagInput.activeFocus ? theme.accent : "#26262c"
                                            border.width: 1

                                            TextInput {
                                                id: addTagInput
                                                anchors.fill: parent
                                                anchors.leftMargin: 6
                                                anchors.rightMargin: 6
                                                verticalAlignment: TextInput.AlignVCenter
                                                color: "#dcdce2"
                                                font.pixelSize: 11
                                                clip: true

                                                function commitNewTag() {
                                                    const raw = text.trim().replace(/^#+/, "").toLowerCase()
                                                    text = ""
                                                    if (raw === "")
                                                        return
                                                    var currentTags = (suggestionCard.rowTags()).slice()
                                                    if (currentTags.indexOf(raw) < 0) {
                                                        currentTags.push(raw)
                                                        tagger.edit(suggestionCard.rowIndex, "tags", currentTags)
                                                    }
                                                }

                                                Keys.onReturnPressed: commitNewTag()
                                                Keys.onEnterPressed: commitNewTag()
                                                onEditingFinished: if (text.trim() !== "") commitNewTag()

                                                Text {
                                                    anchors.fill: parent
                                                    verticalAlignment: Text.AlignVCenter
                                                    visible: addTagInput.text === "" && !addTagInput.activeFocus
                                                    text: "+ " + qsTr("tag")
                                                    color: "#686872"
                                                    font.pixelSize: 10
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        readonly property int rowIndex: index
                        function rowTags() {
                            return modelData.tags ? modelData.tags : []
                        }

                        MouseArea {
                            anchors.fill: parent
                            z: -1
                            onClicked: root.previewPath = modelData.path
                        }
                    }
                }
            }

            // RIGHT: Compact 3D Preview Viewport
            Rectangle {
                SplitView.preferredWidth: Math.min(400, Math.max(260, root.width * 0.35))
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

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#26262c"
        }

        // --- Footer: Select all / Select none + [Apply N] ---
        Rectangle {
            Layout.fillWidth: true
            height: 38
            color: "#141417"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 8

                ToolButton {
                    flat: true
                    implicitHeight: 24
                    enabled: root.suggestionsList.length > 0 && !tagger.running && !vault.busy
                    onClicked: tagger.setAllAccepted(true)
                    contentItem: Text {
                        leftPadding: 8; rightPadding: 8
                        text: qsTr("Select all")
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

                ToolButton {
                    flat: true
                    implicitHeight: 24
                    enabled: root.suggestionsList.length > 0 && !tagger.running && !vault.busy
                    onClicked: tagger.setAllAccepted(false)
                    contentItem: Text {
                        leftPadding: 8; rightPadding: 8
                        text: qsTr("Select none")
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

                Item { Layout.fillWidth: true }

                ToolButton {
                    flat: true
                    implicitHeight: 28
                    enabled: !tagger.running && !vault.busy && root.acceptedCount > 0
                    onClicked: confirmAiApplyPopup.open()
                    contentItem: Text {
                        leftPadding: 14; rightPadding: 14
                        text: {
                            translator.language
                            return qsTr("Apply %n", "", root.acceptedCount)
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
    }

    // --- Confirmation Popup before applying AI suggestions ---
    Popup {
        id: confirmAiApplyPopup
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
                wrapMode: Text.Wrap
                text: {
                    translator.language
                    return qsTr("Rename/move %n files and tag them?", "", root.acceptedCount)
                }
                font.pixelSize: 15
                font.bold: true
                color: "#dcdce2"
            }

            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Ctrl+Z undoes it.")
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
                    onClicked: confirmAiApplyPopup.close()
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
                        confirmAiApplyPopup.close()
                        tagger.apply()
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
