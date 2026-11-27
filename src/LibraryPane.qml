// LibraryPane.qml — left pane: search field, view selector, file list, footer.
// Emits fileSelected(string path) when a row is activated. All strings via
// qsTr(). Codes against the `library` context object (QAbstractListModel).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    Layout.fillHeight: true

    signal fileSelected(string path)

    property int selectedIndex: -1
    property var searchField: searchInput

    ColumnLayout {
        id: rootLayout
        anchors.fill: parent
        spacing: 0

        // --- Search field ---
        Rectangle {
            Layout.fillWidth: true
            height: 44
            color: "#1a1a1a"
            border.color: "#333333"

            TextField {
                id: searchInput
                anchors.fill: parent
                anchors.margins: 8
                placeholderText: qsTr("Search models, tags, categories…")
                onTextChanged: library.filter = text
            }
        }

        // --- View selector ---
        // Categories make this row longer than the pane, so it scrolls sideways.
        Flickable {
            Layout.fillWidth: true
            Layout.preferredHeight: chips.implicitHeight
            contentWidth: chips.implicitWidth
            flickableDirection: Flickable.HorizontalFlick
            boundsBehavior: Flickable.StopAtBounds
            clip: true

        Row {
            id: chips
            spacing: 4
            leftPadding: 6
            rightPadding: 6

            Button {
                text: qsTr("All")
                checkable: true
                checked: library.view === ""
                onClicked: library.view = ""
            }
            Button {
                text: qsTr("Favorites")
                checkable: true
                checked: library.view === ":favorites"
                onClicked: library.view = ":favorites"
            }
            Button {
                text: qsTr("Recent")
                checkable: true
                checked: library.view === ":recent"
                onClicked: library.view = ":recent"
            }
            Button {
                text: qsTr("Duplicates")
                checkable: true
                checked: library.view === ":duplicates"
                onClicked: library.view = ":duplicates"
            }
            Button {
                text: qsTr("Needs attention")
                checkable: true
                checked: library.view === ":unhealthy"
                onClicked: library.view = ":unhealthy"
            }
            Repeater {
                model: library.categories
                delegate: Button {
                    text: modelData
                    checkable: true
                    checked: library.view === modelData
                    onClicked: library.view = modelData
                }
            }
        }
        }

        // --- File list ---
        ListView {
            id: fileList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ScrollBar.vertical: ScrollBar {}
            model: library
            currentIndex: root.selectedIndex
            highlightFollowsCurrentItem: true

            delegate: Rectangle {
                width: fileList.width
                height: 56
                color: ListView.isCurrentItem ? "#2a2a33" : "#1a1a1a"
                border.color: ListView.isCurrentItem ? theme.accent : "transparent"
                border.width: ListView.isCurrentItem ? 1 : 0

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 12

                    // Extension badge
                    Rectangle {
                        width: 32
                        height: 20
                        color: "#2a2a33"
                        radius: theme.radius
                        Text {
                            anchors.centerIn: parent
                            text: model.ext.toUpperCase()
                            font.pixelSize: 10
                            color: theme.accent
                        }
                    }

                    // File name + metadata
                    ColumnLayout {
                        Layout.fillWidth: true
                        Text {
                            text: model.name
                            font.pixelSize: 13
                            font.bold: true
                            color: "#e8e8e8"
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            spacing: 8
                            Text {
                                text: model.dims.x.toLocaleString(Qt.locale(), 'f', 1) +
                                      " × " + model.dims.y.toLocaleString(Qt.locale(), 'f', 1) +
                                      " × " + model.dims.z.toLocaleString(Qt.locale(), 'f', 1) +
                                      " " + qsTr("mm")
                                font.pixelSize: 11
                                color: "#888888"
                            }
                            Text {
                                text: model.triangles >= 0 ?
                                      qsTr("%n triangles", "", model.triangles) :
                                      qsTr("? triangles")
                                font.pixelSize: 11
                                color: "#888888"
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Favorite star
                    Text {
                        text: model.favorite ? qsTr("★") : qsTr("☆")
                        font.pixelSize: 16
                        color: model.favorite ? theme.accent : "#666666"
                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                library.toggleFavorite(model.path)
                            }
                        }
                    }

                    // Health warning dot
                    Rectangle {
                        width: 6
                        height: 6
                        radius: 3
                        color: model.health.length > 0 ? "#ef4444" : "transparent"
                        visible: model.health.length > 0
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: {
                        fileList.currentIndex = index
                        root.selectedIndex = index
                        root.fileSelected(model.path)
                    }
                    onDoubleClicked: {
                        fileList.currentIndex = index
                        root.selectedIndex = index
                        root.fileSelected(model.path)
                    }
                    // Right-click also selects but does not activate
                    onPressed: (mouse) => {
                        if (mouse.button === Qt.RightButton) {
                            fileList.currentIndex = index
                            root.selectedIndex = index
                            root.fileSelected(model.path)
                            mouse.accepted = true
                        }
                    }
                }
            }
        }

        // --- Footer ---
        RowLayout {
            Layout.fillWidth: true
            height: 40

            Text {
                Layout.leftMargin: 10
                text: library.scanning ? qsTr("Scanning… %1").arg(library.scanned) : qsTr("%n files", "", library.count)
                font.pixelSize: 12
                color: "#888888"
                verticalAlignment: Text.AlignVCenter
            }

            Item { Layout.fillWidth: true }

            Button {
                text: qsTr("Scan")
                onClicked: library.scan()
                enabled: !library.scanning
            }

            // The total isn't known until the walk ends, so show a count
            // beside an indeterminate bar rather than a fake percentage.
            ProgressBar {
                visible: library.scanning
                Layout.preferredWidth: 80
                indeterminate: true
            }
        }
    }

    // --- Selection helpers ---
    function selectPrevious() {
        if (fileList.count === 0) return
        var idx = fileList.currentIndex - 1
        if (idx < 0) idx = fileList.count - 1
        fileList.currentIndex = idx
        root.selectedIndex = idx
        var entry = library.get(idx)
        root.fileSelected(entry.path)
    }

    function selectNext() {
        if (fileList.count === 0) return
        var idx = fileList.currentIndex + 1
        if (idx >= fileList.count) idx = 0
        fileList.currentIndex = idx
        root.selectedIndex = idx
        var entry = library.get(idx)
        root.fileSelected(entry.path)
    }

    function openSelected() {
        if (fileList.currentIndex >= 0) {
            var entry = library.get(fileList.currentIndex)
            root.fileSelected(entry.path)
        }
    }

    function toggleFavorite() {
        if (fileList.currentIndex >= 0) {
            library.toggleFavorite(library.get(fileList.currentIndex).path)
        }
    }
}
