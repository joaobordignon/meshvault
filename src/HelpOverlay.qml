// HelpOverlay.qml — full-screen shortcut help shown on ?.
// Lists every keyboard shortcut in a two-column pro-tool overlay. All strings via qsTr().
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
        opacity: 0.82
        MouseArea {
            anchors.fill: parent
            onClicked: root.closed()
        }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 40, 660)
        height: contentCol.implicitHeight + 40
        color: "#141417"
        border.color: "#26262c"
        border.width: 1
        radius: Math.min(6, theme.radius)

        ColumnLayout {
            id: contentCol
            anchors.fill: parent
            anchors.margins: 20
            spacing: 16

            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: qsTr("Keyboard shortcuts")
                    font.pixelSize: 18
                    font.bold: true
                    color: "#dcdce2"
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: qsTr("Press any key or click to close")
                    font.pixelSize: 11
                    color: "#8a8a94"
                }
            }

            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: "#26262c"
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 28

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: 8

                    Repeater {
                        model: [
                            { key: qsTr("?"), desc: qsTr("Show this help") },
                            { key: qsTr("/ or Ctrl+F"), desc: qsTr("Focus search") },
                            { key: qsTr("Esc"), desc: qsTr("Clear search / close overlay") },
                            { key: qsTr("← ↓ ↑ → / H J K"), desc: qsTr("Move in grid") },
                            { key: qsTr("Enter / Space"), desc: qsTr("Open selected / restore in Trash") },
                            { key: qsTr("F2"), desc: qsTr("Rename file") },
                            { key: qsTr("Delete"), desc: qsTr("Move to trash") },
                            { key: qsTr("Ctrl+Z"), desc: qsTr("Undo last action") },
                            { key: qsTr("Ctrl+A"), desc: qsTr("Select all in Trash") },
                            { key: qsTr("Ctrl+= / Ctrl+-"), desc: qsTr("Adjust card size") },
                            { key: qsTr("Q / Ctrl+Q"), desc: qsTr("Quit") }
                        ]
                        delegate: RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            Text {
                                text: modelData.key
                                font.family: "JetBrainsMono Nerd Font"
                                font.pixelSize: 12
                                font.bold: true
                                color: theme.accent
                                Layout.preferredWidth: 132
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.desc
                                font.pixelSize: 12
                                color: "#dcdce2"
                                elide: Text.ElideRight
                            }
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: 8

                    Repeater {
                        model: [
                            { key: qsTr("O"), desc: qsTr("Send to OrcaSlicer") },
                            { key: qsTr("L"), desc: qsTr("Send to Layerling") },
                            { key: qsTr("Shift+O"), desc: qsTr("Open with menu") },
                            { key: qsTr("Ctrl+C"), desc: qsTr("Copy path") },
                            { key: qsTr("Ctrl+Shift+C"), desc: qsTr("Copy for AI agent") },
                            { key: qsTr("Z"), desc: qsTr("Reset view") },
                            { key: qsTr("W"), desc: qsTr("Toggle wireframe") },
                            { key: qsTr("G"), desc: qsTr("Toggle grid") },
                            { key: qsTr("I"), desc: qsTr("Toggle details") },
                            { key: qsTr("F"), desc: qsTr("Toggle favorite") },
                            { key: qsTr("R"), desc: qsTr("Rescan library") }
                        ]
                        delegate: RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            Text {
                                text: modelData.key
                                font.family: "JetBrainsMono Nerd Font"
                                font.pixelSize: 12
                                font.bold: true
                                color: theme.accent
                                Layout.preferredWidth: 116
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.desc
                                font.pixelSize: 12
                                color: "#dcdce2"
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }
    }

    Keys.enabled: root.visible
    Keys.onPressed: {
        root.visible = false
        root.closed()
    }
}
