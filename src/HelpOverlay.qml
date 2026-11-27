// HelpOverlay.qml — full-screen shortcut help shown on ?.
// Lists every keyboard shortcut in a table. All strings via qsTr().
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    anchors.fill: parent
    visible: false

    signal closed()

    Rectangle {
        anchors.fill: parent
        color: "#000000"
        opacity: 0.85
        MouseArea {
            anchors.fill: parent
            onClicked: root.visible = false
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: 24
        width: 560

        Text {
            text: qsTr("Keyboard shortcuts")
            font.pixelSize: 24
            font.bold: true
            color: "#ffffff"
        }

        // Shortcut rows: [key, description]
        Row {
            spacing: 24
            Column {
                spacing: 10
                Repeater {
                    model: [
                        { key: qsTr("?"), desc: qsTr("Show this help") },
                        { key: qsTr("Q"), desc: qsTr("Quit") },
                        { key: qsTr("/"), desc: qsTr("Focus search") },
                        { key: qsTr("Esc"), desc: qsTr("Clear search / deselect") },
                        { key: qsTr("↑ ↓ J K"), desc: qsTr("Select prev / next") },
                        { key: qsTr("Enter Space"), desc: qsTr("Open selected") },
                    ]
                    delegate: Row {
                        spacing: 16
                        Text {
                            text: modelData.key
                            font.pixelSize: 13
                            font.bold: true
                            color: theme.accent
                            width: 120
                        }
                        Text {
                            text: modelData.desc
                            font.pixelSize: 13
                            color: "#e8e8e8"
                        }
                    }
                }
            }
            Column {
                spacing: 10
                Repeater {
                    model: [
                        { key: qsTr("Z"), desc: qsTr("Reset view") },
                        { key: qsTr("W"), desc: qsTr("Toggle wireframe") },
                        { key: qsTr("G"), desc: qsTr("Toggle grid") },
                        { key: qsTr("I"), desc: qsTr("Toggle info panel") },
                        { key: qsTr("F"), desc: qsTr("Toggle favorite") },
                        { key: qsTr("R"), desc: qsTr("Rescan library") },
                        { key: qsTr("O"), desc: qsTr("Send to OrcaSlicer") },
                    ]
                    delegate: Row {
                        spacing: 16
                        Text {
                            text: modelData.key
                            font.pixelSize: 13
                            font.bold: true
                            color: theme.accent
                            width: 120
                        }
                        Text {
                            text: modelData.desc
                            font.pixelSize: 13
                            color: "#e8e8e8"
                        }
                    }
                }
            }
        }

        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            Text {
                text: qsTr("Press any key or click to close")
                font.pixelSize: 11
                color: "#888888"
            }
        }
    }

    Keys.enabled: root.visible
    Keys.onPressed: {
        root.visible = false
        root.closed()
    }
}
