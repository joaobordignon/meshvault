// InfoPanel.qml — right pane (toggleable with I).
// Shows file metadata, category, tags, health warnings, and send-to buttons.
// Buttons are disabled when launcher.available(target) is false.
// launcher.failed messages surface as a toast in Main.qml.
// All strings via qsTr(). Codes against the `library` and `launcher`
// context objects.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    property string source: ""
    Layout.fillHeight: true
    Layout.minimumWidth: 280

    // Look up the library entry for the current source path.
    property var entry: source && library.indexOf(source) >= 0
        ? library.get(library.indexOf(source))
        : null

    ColumnLayout {
        id: rootLayout
        anchors.fill: parent
        spacing: 12
        anchors.margins: 16

        // --- File name ---
        Text {
            text: entry ? entry.name : qsTr("No file selected")
            font.pixelSize: 18
            font.bold: true
            color: "#e8e8e8"
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        // --- Path ---
        Text {
            text: entry ? entry.path : ""
            font.pixelSize: 10
            color: "#888888"
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#333333"
        }

        // --- Metric rows ---
        RowLayout {
            spacing: 8
            Text {
                text: qsTr("Size")
                font.pixelSize: 11
                color: "#888888"
            }
            Text {
                text: entry && entry.size >= 0 ?
                      (entry.size / 1024).toLocaleString(Qt.locale(), 'f', 1) + " " + qsTr("KB") :
                      qsTr("–")
                font.pixelSize: 11
                color: "#e8e8e8"
            }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            spacing: 8
            Text {
                text: qsTr("Dimensions")
                font.pixelSize: 11
                color: "#888888"
            }
            Text {
                text: entry ?
                      entry.dims.x.toLocaleString(Qt.locale(), 'f', 1) + " × " +
                      entry.dims.y.toLocaleString(Qt.locale(), 'f', 1) + " × " +
                      entry.dims.z.toLocaleString(Qt.locale(), 'f', 1) + " " + qsTr("mm") :
                      qsTr("–")
                font.pixelSize: 11
                color: "#e8e8e8"
            }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            spacing: 8
            Text {
                text: qsTr("Triangles")
                font.pixelSize: 11
                color: "#888888"
            }
            Text {
                text: entry && entry.triangles >= 0 ?
                      entry.triangles.toLocaleString(Qt.locale()) : qsTr("–")
                font.pixelSize: 11
                color: "#e8e8e8"
            }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            spacing: 8
            Text {
                text: qsTr("Volume")
                font.pixelSize: 11
                color: "#888888"
            }
            Text {
                text: entry && entry.volumeMm3 >= 0 ?
                      (entry.volumeMm3 / 1000).toLocaleString(Qt.locale(), 'f', 2) + " " + qsTr("cm³") :
                      qsTr("–")
                font.pixelSize: 11
                color: "#e8e8e8"
            }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            spacing: 8
            Text {
                text: qsTr("Manifold")
                font.pixelSize: 11
                color: "#888888"
            }
            Text {
                text: entry ?
                      (entry.manifold === 1 ? qsTr("Yes") :
                       entry.manifold === 0 ? qsTr("No") : qsTr("Unknown")) :
                      qsTr("–")
                font.pixelSize: 11
                color: "#e8e8e8"
            }
            Item { Layout.fillWidth: true }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#333333"
        }

        // --- Category ---
        Text {
            text: qsTr("Category")
            font.pixelSize: 11
            color: "#888888"
            Layout.alignment: Qt.AlignLeft
        }
        Text {
            text: entry ? entry.category : qsTr("–")
            font.pixelSize: 12
            color: "#e8e8e8"
            Layout.fillWidth: true
        }

        // --- Tags ---
        Text {
            text: qsTr("Tags")
            font.pixelSize: 11
            color: "#888888"
            Layout.alignment: Qt.AlignLeft
        }
        RowLayout {
            spacing: 4
            Repeater {
                model: entry ? entry.tags : []
                delegate: Rectangle {
                    color: "#2a2a33"
                    radius: theme.radius
                    Text {
                        anchors.centerIn: parent
                        anchors.margins: 4
                        text: modelData
                        font.pixelSize: 10
                        color: theme.accent
                    }
                }
            }
        }

        // --- Health warnings ---
        ColumnLayout {
            spacing: 4
            Repeater {
                model: entry ? entry.health : []
                delegate: RowLayout {
                    spacing: 6
                    Rectangle {
                        width: 6
                        height: 6
                        radius: 3
                        color: "#ef4444"
                    }
                    Text {
                        text: modelData
                        font.pixelSize: 11
                        color: "#ef4444"
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
            }
            visible: entry && entry.health.length > 0
        }

        Item { Layout.fillWidth: true }

        // --- Action buttons ---
        RowLayout {
            spacing: 8
            Button {
                text: qsTr("Send to OrcaSlicer")
                onClicked: infoPane.sendToOrca()
                enabled: launcher.available("orca") && source !== ""
            }
            Button {
                text: qsTr("Send to FreeCAD")
                onClicked: launcher.send("freecad", source)
                enabled: launcher.available("freecad") && source !== ""
            }
            Button {
                text: qsTr("Send to Layerling")
                onClicked: launcher.send("layerling", source)
                enabled: launcher.available("layerling") && source !== ""
            }
        }
        RowLayout {
            spacing: 8
            Button {
                text: qsTr("Show in folder")
                onClicked: launcher.send("folder", source)
                enabled: source !== ""
            }
            Button {
                text: entry && entry.favorite ? qsTr("Unfavorite") : qsTr("Favorite")
                onClicked: library.toggleFavorite(source)
                enabled: source !== ""
            }
        }
    }

    // --- Public API ---
    function sendToOrca() {
        if (source !== "") {
            launcher.send("orca", source)
        }
    }
}
