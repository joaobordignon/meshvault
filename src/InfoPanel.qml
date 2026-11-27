// InfoPanel.qml — right pane (toggle with I).
// Geometry numbers come from the loaded mesh, so files opened from outside
// the library (dropped, or passed on the command line) show them too; the
// library entry adds category, tags, health and the favorite flag.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import MeshVault

Rectangle {
    id: root
    property string source: ""
    property var mesh: null        // the viewer's MeshGeometry
    color: "#141417"

    Material.roundedScale: theme.radius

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
        const row = root.source ? library.indexOf(root.source) : -1
        return row >= 0 ? library.get(row) : null
    }
    readonly property bool ready: mesh && mesh.status === MeshGeometry.Ready

    function number(v, decimals) {
        translator.language
        return Number(v).toLocaleString(Qt.locale(), 'f', decimals)
    }
    function fileSize(bytes) {
        translator.language
        if (bytes >= 1048576) return qsTr("%1 MB").arg(number(bytes / 1048576, 1))
        return qsTr("%1 KB").arg(number(Math.max(bytes / 1024, 0.1), 1))
    }
    function baseName(path) { return path.substring(path.lastIndexOf("/") + 1) }

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: scroll.availableWidth
            spacing: 14

            Item { Layout.preferredHeight: 4 }

            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 16; Layout.rightMargin: 16
                text: root.source ? root.baseName(root.source) : qsTr("No file selected")
                font.pixelSize: 17
                font.bold: true
                color: "#ececf0"
                wrapMode: Text.WrapAnywhere
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 16; Layout.rightMargin: 16
                visible: root.source !== ""
                text: root.source
                font.pixelSize: 11
                color: "#7a7a84"
                wrapMode: Text.WrapAnywhere
            }

            // --- Numbers ---
            GridLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 16; Layout.rightMargin: 16
                visible: root.source !== ""
                columns: 2
                columnSpacing: 16
                rowSpacing: 8

                component Key: Label { color: "#7a7a84"; font.pixelSize: 12 }
                component Value: Label {
                    color: "#dcdce2"; font.pixelSize: 12
                    Layout.fillWidth: true; elide: Text.ElideRight
                }

                Key { text: qsTr("Size") }
                Value { text: root.entry ? root.fileSize(root.entry.size) : "–" }

                Key { text: qsTr("Dimensions") }
                Value {
                    text: root.ready
                        ? qsTr("%1 × %2 × %3 mm").arg(root.number(root.mesh.size.x, 1))
                              .arg(root.number(root.mesh.size.y, 1)).arg(root.number(root.mesh.size.z, 1))
                        : "–"
                }

                Key { text: qsTr("Triangles") }
                Value { text: root.ready ? root.number(root.mesh.triangles, 0) : "–" }

                Key { text: qsTr("Volume") }
                Value { text: root.ready ? qsTr("%1 cm³").arg(root.number(root.mesh.volume / 1000, 2)) : "–" }

                Key { text: qsTr("Manifold") }
                Value {
                    text: !root.ready ? "–" : root.mesh.manifold ? qsTr("Yes") : qsTr("No")
                    color: root.ready && !root.mesh.manifold ? "#f59e0b" : "#dcdce2"
                }

                Key { text: qsTr("Category"); visible: root.entry !== null }
                Value { text: root.entry ? root.entry.category : ""; visible: root.entry !== null }
            }

            // --- Tags ---
            Flow {
                Layout.fillWidth: true
                Layout.leftMargin: 16; Layout.rightMargin: 16
                spacing: 6
                visible: root.entry !== null && root.entry.tags.length > 0
                Repeater {
                    model: root.entry ? root.entry.tags : []
                    delegate: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: "#22222a"
                        width: tagLabel.implicitWidth + 14
                        height: tagLabel.implicitHeight + 6
                        Label {
                            id: tagLabel
                            anchors.centerIn: parent
                            text: modelData
                            font.pixelSize: 11
                            color: "#b4b4bc"
                        }
                    }
                }
            }

            // --- Health ---
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 16; Layout.rightMargin: 16
                spacing: 4
                visible: root.entry !== null && root.entry.health.length > 0
                Repeater {
                    model: root.entry ? root.entry.health : []
                    delegate: Label {
                        Layout.fillWidth: true
                        text: "⚠  " + modelData
                        color: "#f59e0b"
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 16; Layout.rightMargin: 16
                height: 1
                color: "#26262c"
                visible: root.source !== ""
            }

            // --- Actions ---
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 12; Layout.rightMargin: 12
                spacing: 2
                visible: root.source !== ""

                component Action: Button {
                    Layout.fillWidth: true
                    flat: true
                    Material.roundedScale: theme.radius
                    contentItem: Label {
                        text: parent.text
                        color: parent.enabled ? "#dcdce2" : "#55555c"
                        horizontalAlignment: Text.AlignLeft
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                }

                Action {
                    text: qsTr("Send to OrcaSlicer") + "   O"
                    enabled: launcher.available("orca")
                    onClicked: launcher.send("orca", root.source)
                }
                Action {
                    text: qsTr("Send to FreeCAD")
                    enabled: launcher.available("freecad")
                    onClicked: launcher.send("freecad", root.source)
                }
                Action {
                    text: qsTr("Send to Layerling")
                    enabled: launcher.available("layerling")
                    onClicked: launcher.send("layerling", root.source)
                }
                Action {
                    text: qsTr("Show in folder")
                    onClicked: launcher.send("folder", root.source)
                }
                Action {
                    visible: root.entry !== null
                    text: (root.entry && root.entry.favorite ? qsTr("Remove from favorites") : qsTr("Add to favorites")) + "   F"
                    onClicked: library.toggleFavorite(root.source)
                }
            }

            Item { Layout.preferredHeight: 8 }
        }
    }
}
