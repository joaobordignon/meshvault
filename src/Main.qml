// Main.qml — the single MeshVault window.
// Shell: left library pane, center 3D viewer, right info pane (toggleable),
// shortcuts, drag-and-drop, and the help overlay. Every user-visible string
// goes through qsTr() and every radius uses theme.radius.
// Codes against the C++ headers: library, launcher, theme, translator,
// initialFile, and import MeshVault → MeshGeometry.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: root
    width: 1280
    height: 800
    visible: true
    title: qsTr("MeshVault")
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    // Mirror the whole UI for right-to-left languages.
    LayoutMirroring.enabled: translator.language === "ar" ||
                             translator.language === "he" ||
                             translator.language === "fa" ||
                             translator.language === "ur"

    // --- UI state ---
    property string currentPath: ""
    property bool showInfo: false
    property bool showHelp: false

    // --- Shortcuts ---
    // Letter shortcuts are disabled while the search field has focus so they
    // do not fire while typing.
    Shortcut {
        sequence: "?"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: root.showHelp = true
    }
    Shortcut {
        sequence: "Q"
        context: Qt.ApplicationShortcut
        onActivated: Qt.quit()
    }
    Shortcut {
        sequence: "Ctrl+Q"
        context: Qt.ApplicationShortcut
        onActivated: Qt.quit()
    }
    Shortcut {
        sequence: "/"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: libraryPane.searchField.focus = true
    }
    Shortcut {
        sequence: "Esc"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (root.showHelp) {
                root.showHelp = false
            } else if (libraryPane.searchField.activeFocus || libraryPane.searchField.text !== "") {
                // Leave the field too, so letter shortcuts work again.
                libraryPane.searchField.text = ""
                libraryPane.searchField.focus = false
                root.contentItem.forceActiveFocus()
            } else {
                libraryPane.selectedIndex = -1
            }
        }
    }
    Shortcut {
        sequence: "Up"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: libraryPane.selectPrevious()
    }
    Shortcut {
        sequence: "Down"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: libraryPane.selectNext()
    }
    Shortcut {
        sequence: "J"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: libraryPane.selectPrevious()
    }
    Shortcut {
        sequence: "K"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: libraryPane.selectNext()
    }
    Shortcut {
        sequence: "Enter"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: libraryPane.openSelected()
    }
    Shortcut {
        sequence: "Space"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: libraryPane.openSelected()
    }
    Shortcut {
        sequence: "Z"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: viewerPane.resetView()
    }
    Shortcut {
        sequence: "W"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: viewerPane.toggleWireframe()
    }
    Shortcut {
        sequence: "G"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: viewerPane.toggleGrid()
    }
    Shortcut {
        sequence: "I"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: root.showInfo = !root.showInfo
    }
    Shortcut {
        sequence: "F"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: libraryPane.toggleFavorite()
    }
    Shortcut {
        sequence: "R"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: library.scan()
    }
    Shortcut {
        sequence: "O"
        context: Qt.ApplicationShortcut
        enabled: !libraryPane.searchField.focus
        onActivated: if (root.currentPath !== "") launcher.send("orca", root.currentPath)
    }

    // --- Layout ---
    RowLayout {
        id: rootLayout
        anchors.fill: parent
        spacing: 0

        LibraryPane {
            id: libraryPane
            Layout.fillHeight: true
            Layout.minimumWidth: 260
            Layout.preferredWidth: 320
            onFileSelected: function (path) {
                root.currentPath = path
                library.markOpened(path)
            }
        }

        ViewerPane {
            id: viewerPane
            Layout.fillWidth: true
            Layout.fillHeight: true
            source: root.currentPath
        }

        InfoPanel {
            id: infoPane
            visible: root.showInfo
            Layout.fillHeight: true
            Layout.minimumWidth: 280
            Layout.preferredWidth: 320
            source: root.currentPath
            mesh: viewerPane.mesh
        }
    }

    // --- Drag and drop: open any mesh file dropped onto the window ---
    DropArea {
        anchors.fill: parent
        onDropped: function (drop) {
            var url = drop.mimeData.urls[0]
            if (url && url.isLocalFile()) {
                var path = url.toLocalFile()
                root.currentPath = path
                library.markOpened(path)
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

    // --- Startup: open the file passed on the command line ---
    Component.onCompleted: function () {
        if (initialFile) {
            root.currentPath = initialFile
            library.markOpened(initialFile)
        }
    }

    // --- Toast for launcher failures ---
    Connections {
        target: launcher
        function onFailed(message) {
            toast.text = message
            toast.open()
        }
    }

    Rectangle {
        id: toast
        property string text: ""
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 24
        width: 320
        height: 48
        color: "#1a1a1a"
        radius: theme.radius
        border.color: theme.accent
        visible: false
        opacity: 0
        Behavior on opacity { NumberAnimation { duration: 200 } }

        Text {
            anchors.centerIn: parent
            text: toast.text
            color: "#ffffff"
            font.pixelSize: 13
        }

        Timer {
            id: toastTimer
            interval: 3000
            repeat: false
            triggeredOnStart: false
            onTriggered: toast.visible = false
        }

        function open() {
            visible = true
            opacity = 1
            toastTimer.restart()
        }
    }
}
