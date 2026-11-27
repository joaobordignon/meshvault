// ViewerPane.qml — center pane: the 3D viewer.
// Print files are Z-up in millimetres, so the mesh sits in an "upright" node
// rotated -90° on X (Qt Quick 3D is Y-up) and is moved so its bounding box
// centre is at the origin. The camera hangs off an orbit pivot and is framed
// from the mesh radius, so a 5 mm part and a 2 m part both fill the view.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick3D
import QtQuick3D.Helpers
import MeshVault

Item {
    id: root

    property string source: ""
    property bool wireframe: false
    property bool gridVisible: true
    readonly property alias mesh: meshGeometry

    readonly property bool ready: meshGeometry.status === MeshGeometry.Ready
    readonly property real radius: Math.max(meshGeometry.radius, 1)
    // Distance that fits a sphere of `radius` in the narrower of the vertical
    // (60°) and horizontal field of view, with a little air around it. Tiled
    // windows are often portrait, where the horizontal angle is the tight one.
    readonly property real halfFov: {
        const v = Math.PI / 6
        const aspect = Math.max(view3D.width, 1) / Math.max(view3D.height, 1)
        return Math.min(v, Math.atan(Math.tan(v) * aspect))
    }
    readonly property real homeDistance: radius / Math.sin(halfFov) * 1.1

    // A round grid step (1, 2 or 5 × 10^n mm) of about a fifth of the radius.
    readonly property real gridStep: {
        const raw = radius / 5
        const p = Math.pow(10, Math.floor(Math.log(raw) / Math.LN10))
        const m = raw / p
        return (m < 1.5 ? 1 : m < 3.5 ? 2 : m < 7.5 ? 5 : 10) * p
    }

    MeshGeometry {
        id: meshGeometry
        source: root.source
        wireframe: root.wireframe
        // Deferred so the radius-based bindings have caught up with the new mesh.
        onStatusChanged: if (status === MeshGeometry.Ready) Qt.callLater(root.resetView)
    }

    View3D {
        id: view3D
        anchors.fill: parent

        environment: SceneEnvironment {
            clearColor: "#0e0e10"
            backgroundMode: SceneEnvironment.Color
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
        }

        Node {
            id: pivot
            eulerRotation: Qt.vector3d(-25, 35, 0)

            PerspectiveCamera {
                id: camera
                z: root.homeDistance
                fieldOfView: 60
                // Clip planes follow the zoom so close-ups and huge parts
                // both render without z-fighting or cut-offs.
                clipNear: Math.max(z * 0.01, 0.01)
                clipFar: z * 20 + root.radius * 4

                // The key light rides with the camera, so the side you look at
                // is always lit.
                DirectionalLight {
                    eulerRotation: Qt.vector3d(-20, -25, 0)
                    brightness: 1.0
                }
            }
        }

        DirectionalLight {
            eulerRotation: Qt.vector3d(-70, 30, 0)
            brightness: 0.45
            ambientColor: "#3a3a40"
        }

        Node {
            id: upright
            eulerRotation.x: -90

            Model {
                visible: root.ready
                position: meshGeometry.center.times(-1)
                geometry: meshGeometry
                materials: PrincipledMaterial {
                    baseColor: root.wireframe ? theme.accent : "#a3a3ab"
                    roughness: 0.55
                    metalness: 0.05
                    // Real-world STLs often have flipped or open faces; draw
                    // both sides rather than showing holes.
                    cullMode: PrincipledMaterial.NoCulling
                    lighting: root.wireframe ? PrincipledMaterial.NoLighting : PrincipledMaterial.FragmentLighting
                }
            }
        }

        // The floor under the part, on the bed plane (the mesh's lowest Z).
        Model {
            visible: root.ready && root.gridVisible
            y: -meshGeometry.size.z / 2
            eulerRotation.x: -90
            geometry: GridGeometry {
                horizontalLines: 21
                verticalLines: 21
                horizontalStep: root.gridStep
                verticalStep: root.gridStep
            }
            materials: PrincipledMaterial {
                baseColor: "#3a3a42"
                lighting: PrincipledMaterial.NoLighting
            }
        }
    }

    OrbitCameraController {
        id: orbit
        anchors.fill: parent
        origin: pivot
        camera: camera
        automaticClipping: false
        enabled: root.ready
    }

    // Right-drag pans, like most CAD and slicer apps; Ctrl+drag still works.
    DragHandler {
        target: null
        acceptedButtons: Qt.RightButton
        enabled: root.ready
        onActiveChanged: active ? orbit.startPan(Qt.vector2d(centroid.position.x, centroid.position.y))
                                : orbit.endPan()
        onCentroidChanged: if (active) orbit.panEvent(Qt.vector2d(centroid.position.x, centroid.position.y))
    }

    // --- Overlays ---
    BusyIndicator {
        anchors.centerIn: parent
        running: meshGeometry.status === MeshGeometry.Loading
        visible: running
    }

    Label {
        anchors.centerIn: parent
        width: Math.min(parent.width * 0.7, 520)
        visible: meshGeometry.status === MeshGeometry.Error
        text: qsTr("Couldn't open this file: %1").arg(meshGeometry.error)
        color: "#ef4444"
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
    }

    Label {
        anchors.centerIn: parent
        visible: meshGeometry.status === MeshGeometry.Null
        text: qsTr("Pick a file from the library, or drop one here")
        color: "#77777f"
    }

    // Dimensions, bottom left, so size is readable without the info panel.
    Label {
        anchors { left: parent.left; bottom: parent.bottom; margins: 16 }
        visible: root.ready
        color: "#9a9aa2"
        font.pixelSize: 12
        text: {
            translator.language
            const s = meshGeometry.size
            const f = v => Number(v).toLocaleString(Qt.locale(), 'f', 1)
            return qsTr("%1 × %2 × %3 mm").arg(f(s.x)).arg(f(s.y)).arg(f(s.z))
                 + (root.wireframe ? "  ·  " + qsTr("Wireframe") : "")
        }
    }

    Row {
        anchors { right: parent.right; bottom: parent.bottom; margins: 12 }
        spacing: 8
        visible: root.ready

        Label {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Zoom")
            font.pixelSize: 12
            color: "#77777f"
        }
        // Slider position is zoom on a log scale: 1 = framed, left = farther.
        Slider {
            id: zoomSlider
            width: 140
            from: -2; to: 3; value: 0
            onMoved: camera.z = root.homeDistance / Math.pow(2, value)
        }
    }

    // Keep the slider honest when the wheel or a pinch zooms.
    Connections {
        target: camera
        function onZChanged() {
            if (!zoomSlider.pressed && camera.z > 0)
                zoomSlider.value = Math.log(root.homeDistance / camera.z) / Math.LN2
        }
    }

    // --- Public API ---
    function resetView() {
        pivot.position = Qt.vector3d(0, 0, 0)
        pivot.eulerRotation = Qt.vector3d(-25, 35, 0)
        camera.z = root.homeDistance
    }

    function toggleWireframe() { root.wireframe = !root.wireframe }
    function toggleGrid() { root.gridVisible = !root.gridVisible }
}
