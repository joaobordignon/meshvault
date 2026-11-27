// ViewerPane.qml — center pane: 3D viewer.
// Shows the mesh at `source` using Qt Quick 3D: View3D, orbit/pan camera,
// wheel zoom, lights, grid floor, and an overlay with loading/error state.
// Z-up model files are rotated -90° on X so Z points up on screen.
// All strings via qsTr(). Codes against import MeshVault → MeshGeometry.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick3D
import QtQuick3D.Helpers
import MeshVault

Item {
    id: root
    Layout.fillWidth: true
    Layout.fillHeight: true

    property string source: ""
    property bool wireframe: false
    property bool gridVisible: true

    View3D {
        id: view3D
        anchors.fill: parent

        SceneEnvironment {
            clearColor: "#0e0e10"
        }

        PerspectiveCamera {
            id: camera
            position: Qt.vector3d(0, 0, 10)
            eulerRotation.x: -25
            eulerRotation.y: 45
        }

        OrbitCameraController {
            id: orbitController
            camera: camera
            origin: Qt.vector3d(0, 0, 0)
        }

        DirectionalLight {
            position: Qt.vector3d(1, 1, 2)
            eulerRotation: Qt.vector3d(30, -45, 0)
            brightness: 0.8
        }

        DirectionalLight {
            position: Qt.vector3d(-1, -1, 1)
            eulerRotation: Qt.vector3d(-30, 45, 0)
            brightness: 0.4
        }

        Model {
            id: model
            scale: Qt.vector3d(1, 1, 1)
            eulerRotation.x: -90
            geometry: meshGeometry
            materials: [
                PrincipledMaterial {
                    id: modelMaterial
                    baseColor: meshGeometry.wireframe ? theme.accent : "#888888"
                    roughness: 0.6
                    metalness: 0.2
                }
            ]
            visible: meshGeometry.status === MeshGeometry.Ready
        }

        // Grid floor at the model's base
        Model {
            id: gridModel
            position: Qt.vector3d(0, 0, 0)
            eulerRotation.x: -90
            geometry: GridGeometry {}
            materials: [
                PrincipledMaterial {
                    baseColor: "#333333"
                    roughness: 1.0
                    metalness: 0.0
                    lighting: PrincipledMaterial.NoLighting
                }
            ]
            visible: root.gridVisible && meshGeometry.status === MeshGeometry.Ready
        }

        // Axis lines (subtle)
        Model {
            id: axisX
            position: Qt.vector3d(5, 0, 0)
            eulerRotation.x: -90
            geometry: CylinderGeometry {
                radius: 0.1
                length: 10
                rings: 8
            }
            materials: [
                PrincipledMaterial { baseColor: "#ef4444"; lighting: PrincipledMaterial.NoLighting }
            ]
            visible: meshGeometry.status === MeshGeometry.Ready
        }
        Model {
            id: axisY
            position: Qt.vector3d(0, 5, 0)
            geometry: CylinderGeometry {
                radius: 0.1
                length: 10
                rings: 8
            }
            materials: [
                PrincipledMaterial { baseColor: "#10b981"; lighting: PrincipledMaterial.NoLighting }
            ]
            visible: meshGeometry.status === MeshGeometry.Ready
        }
        Model {
            id: axisZ
            position: Qt.vector3d(0, 0, 5)
            eulerRotation.y: 90
            geometry: CylinderGeometry {
                radius: 0.1
                length: 10
                rings: 8
            }
            materials: [
                PrincipledMaterial { baseColor: "#3b82f6"; lighting: PrincipledMaterial.NoLighting }
            ]
            visible: meshGeometry.status === MeshGeometry.Ready
        }
    }

    MeshGeometry {
        id: meshGeometry
        source: root.source
        wireframe: root.wireframe
    }

    // --- Overlay: loading spinner, error text, zoom slider ---
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Loading spinner (centered)
        BusyIndicator {
            Layout.alignment: Qt.AlignCenter
            running: meshGeometry.status === MeshGeometry.Loading
            visible: meshGeometry.status === MeshGeometry.Loading
        }

        // Error text (centered)
        Text {
            Layout.alignment: Qt.AlignCenter
            text: meshGeometry.error
            color: "#ef4444"
            visible: meshGeometry.status === MeshGeometry.Error
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignCenter
            width: parent.width * 0.6
        }

        // Zoom slider (bottom right)
        RowLayout {
            Layout.alignment: Qt.AlignRight | Qt.AlignBottom
            Layout.margins: 16
            spacing: 8

            Text {
                text: qsTr("Zoom")
                font.pixelSize: 11
                color: "#888888"
            }

            Slider {
                id: zoomSlider
                from: 0.25
                to: 4.0
                value: 1.0
                width: 120
                onValueChanged: {
                    orbitController.zoomFactor = value
                }
            }
        }
    }

    // --- Public API ---
    function resetView() {
        orbitController.viewAll()
    }

    function toggleWireframe() {
        root.wireframe = !root.wireframe
    }

    function toggleGrid() {
        root.gridVisible = !root.gridVisible
    }
}
