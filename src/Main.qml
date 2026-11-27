// STUB — hermes implements.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

ApplicationWindow {
    width: 1280; height: 800; visible: true; title: "MeshVault"; color: "#0e0e10"
    Material.theme: Material.Dark
    Material.accent: theme.accent
    Label { anchors.centerIn: parent; text: qsTr("MeshVault") }
}
