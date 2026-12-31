import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Stems

// The song coming apart: its waveform on top, a bright line moving across it
// as the split really does, and strands running down from there into a lane
// for each stem. When it's done, the lanes grow into the mixer's rows.
//
// Every waveform here is real. A stem that isn't known yet only gets a plain
// line as far as the split has come.
Item {
    id: view

    readonly property var split: backend.split
    // Whether another song is open behind this.
    property bool over: false
    // The space under the mixer's rows once the song is open.
    property real reserve: 0
    signal closed()

    readonly property bool calm: backend.reducedMotion
    readonly property bool small: height < 520
    readonly property bool opening: split.stage === "opening"
    readonly property bool mirrored: Qt.application.layoutDirection === Qt.RightToLeft

    // The same places TrackRow has its waveform, so nothing jumps sideways.
    readonly property real waveX: 16 + (mirrored ? 10 : 258)
    readonly property real waveWidth: Math.max(1, width - 32 - 268)
    readonly property real songY: header.y + header.height + (small ? 6 : 14)
    readonly property real songHeight: small ? 40 : 76
    readonly property real lanesY: songY + songHeight + (small ? 20 : 40)
    readonly property int count: split.stems.length
    readonly property real gap: small ? 4 : 8
    readonly property real laneHeight: Math.max(16, Math.min(110, (height - lanesY - 14 - gap * (count - 1)) / Math.max(1, count)))
    // The mixer's rows, as Main.qml lays them out.
    readonly property real rowHeight: Math.max(72, Math.min(130, (height - reserve - 62 - 8 * (count - 1)) / Math.max(1, count)))

    // Where the line is now, following the split's own progress smoothly, and
    // the one clock that everything moving here goes by.
    property real shown: 0
    property real flow: 0
    readonly property real lineX: waveX + shown * waveWidth
    readonly property bool measured: split.part >= 0
    readonly property real breath: calm ? 0.35 : 0.35 + 0.17 * Math.sin(flow * 4)
    // 0 while splitting, 1 when the lanes have become the mixer's rows.
    property real settled: 0

    function laneY(i) { return lanesY + i * (laneHeight + gap) }
    function follow() {
        if (measured && (calm || split.part < shown))
            shown = split.part
    }

    Timer {
        interval: 40
        repeat: true
        running: view.visible && !view.calm && !view.opening && win.visibility !== Window.Minimized
        onTriggered: {
            view.flow += 0.02
            if (view.measured)
                view.shown += (view.split.part - view.shown) * 0.12
        }
    }

    Connections {
        target: view.split
        function onProgressChanged() { view.follow() }
        function onStageChanged() {
            // Each step starts from the left again.
            if (!view.measured || view.split.part === 0)
                view.shown = 0
            view.follow()
            if (view.opening && !view.over)
                settle.restart()
        }
        function onJobChanged() {
            if (!view.opening) {
                settle.stop()
                leave.stop()
                view.settled = 0
                view.opacity = 1
                view.shown = 0
            }
        }
    }
    onCalmChanged: follow()

    NumberAnimation {
        id: settle
        target: view
        property: "settled"
        from: 0
        to: 1
        duration: view.calm ? 0 : 650
        easing.type: Easing.InOutCubic
        onFinished: view.leaveWhenReady()
    }
    NumberAnimation {
        id: leave
        target: view
        property: "opacity"
        to: 0
        duration: view.calm ? 0 : 260
        onFinished: view.split.end()
    }
    function leaveWhenReady() {
        if (opening && settled === 1 && mixer.loaded)
            leave.restart()
    }
    Connections {
        target: mixer
        function onLoadedChanged() { view.leaveWhenReady() }
    }

    function stepLabel(step) {
        switch (step.key) {
        case "download": return qsTr("Download")
        case "send": return qsTr("Send")
        case "load": return qsTr("Load model")
        case "return": return qsTr("Bring back")
        }
        return step.model.replace(" v1-Small", "")
    }

    function sentence() {
        const second = split.targets.length === 2
        switch (split.stage) {
        case "download": return qsTr("Getting the audio from the link")
        case "connecting": return backend.status.replace("…", "")
        case "sending": return qsTr("Sending the song to %1").arg(split.host)
        case "waiting": return split.host.length > 0 ? qsTr("Waiting for %1 to finish another split").arg(split.host)
                                                     : qsTr("Waiting for another split to finish")
        case "loading": return split.model.length > 0 ? qsTr("Getting %1 ready").arg(split.model) : qsTr("Getting the model ready")
        case "downloading": return qsTr("Downloading %1, which only happens once").arg(split.model)
        case "splitting": return second ? qsTr("Finding the guitar and piano in what's left")
                                : split.targets.length === 6 ? qsTr("Pulling six instruments out of the song")
                                                             : qsTr("Pulling the vocals, drums and bass out of the song")
        case "mixing": return qsTr("Taking the guitar and piano out of the rest")
        case "returning": return qsTr("Bringing the stems back from %1").arg(split.host)
        case "opening": return qsTr("Opening the stems")
        }
        return ""
    }

    function timing() {
        const parts = [Math.round(split.overall * 100).toLocaleString(Qt.locale(), "f", 0) + "%", win.clock(split.elapsed)]
        if (split.left >= 90)
            parts.push(qsTr("about %n minutes left", "", Math.round(split.left / 60)))
        else if (split.left >= 0)
            parts.push(qsTr("about %n seconds left", "", Math.max(5, Math.ceil(split.left / 5) * 5)))
        return parts.join("  ·  ")
    }

    Rectangle {
        anchors.fill: parent
        color: win.color
        // Clicks don't reach what's behind.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (wheel) => wheel.accepted = true }
    }

    ColumnLayout {
        id: header
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        anchors.topMargin: view.small ? 6 : 14
        spacing: view.small ? 4 : 10
        opacity: Math.max(0, 1 - view.settled * 2)

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                font.pixelSize: 18
                font.weight: Font.DemiBold
                text: backend.song
            }
            Label {
                color: win.dim
                text: view.split.host.length > 0 ? qsTr("on %1").arg(view.split.host) : qsTr("on this computer")
            }
            Button {
                visible: view.over
                flat: true
                text: qsTr("Back to the song")
                onClicked: view.closed()
            }
            Button {
                flat: true
                enabled: !view.opening
                text: view.over ? qsTr("Cancel") : qsTr("Cancel (Esc)")
                onClicked: backend.cancel()
            }
        }

        // The steps, each with its own bar.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: view.split.steps
                delegate: ColumnLayout {
                    id: step
                    required property var modelData
                    readonly property bool now: modelData.state === "now"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    spacing: 4
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 3
                        radius: 1.5
                        color: "#2a2a30"
                        Rectangle {
                            anchors.left: parent.left
                            height: parent.height
                            radius: 1.5
                            color: theme.accent
                            // With no progress to show, the whole bar glows.
                            width: parent.width * (step.modelData.state === "done" ? 1 : !step.now ? 0 : view.measured ? view.shown : 1)
                            opacity: step.now && !view.measured ? view.breath : step.now ? 1 : 0.55
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        font.pixelSize: 13
                        font.weight: step.now ? Font.DemiBold : Font.Normal
                        color: step.now ? "white" : win.dim
                        opacity: step.modelData.state === "next" ? 0.7 : 1
                        text: (step.modelData.state === "done" ? "✓ " : "") + view.stepLabel(step.modelData)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                objectName: "splitSentence"
                Layout.fillWidth: true
                elide: Text.ElideRight
                font.pixelSize: 15
                text: view.sentence()
            }
            Label {
                color: win.dim
                font.features: { "tnum": 1 }
                text: view.timing()
            }
        }
        Label {
            Layout.fillWidth: true
            visible: !view.small && !view.over
            elide: Text.ElideRight
            color: win.dim
            font.pixelSize: 13
            text: backend.queued > 0 ? qsTr("%n more waiting to split after this one.", "", backend.queued)
                                     : qsTr("Open or Recent plays another song while this one splits.")
        }
    }

    // The song itself.
    Item {
        id: song
        x: 0
        y: view.songY
        width: parent.width
        height: view.songHeight
        opacity: Math.max(0, 1 - view.settled * 2)
        readonly property bool active: view.split.source === "song"
        readonly property bool sending: view.split.stage === "sending"

        Label {
            anchors.left: parent.left
            anchors.leftMargin: 30
            anchors.verticalCenter: parent.verticalCenter
            width: 220
            elide: Text.ElideRight
            font.pixelSize: 16
            font.weight: Font.DemiBold
            color: "#b9b9c2"
            text: qsTr("The whole song")
        }
        // Until its audio has been read.
        Rectangle {
            x: view.waveX
            width: view.waveWidth
            anchors.verticalCenter: parent.verticalCenter
            height: 2
            color: "#4a4a52"
            opacity: view.breath * 2
            visible: view.split.waves >= 0 && view.split.known("song") === 0
        }
        WaveItem {
            x: view.waveX
            width: view.waveWidth
            height: parent.height
            split: view.split
            name: "song"
            color: "#a9a9b2"
        }
        // What has been taken apart is dimmed, and so is what still has to be
        // sent, or everything while something else is going on.
        Rectangle {
            x: song.sending ? view.lineX : view.waveX
            width: song.sending ? view.waveX + view.waveWidth - view.lineX : song.active ? view.lineX - view.waveX : view.waveWidth
            height: parent.height
            color: win.color
            opacity: song.active || song.sending ? 0.62 : view.breath + 0.15
        }
    }

    Repeater {
        id: lanes
        model: view.split.stems
        delegate: Rectangle {
            id: lane
            required property int index
            required property string modelData
            readonly property color hue: win.stemColor(modelData)
            // 0: nothing known, 1: as far as it's been split, 2: all of it.
            readonly property int known: view.split.waves >= 0 ? view.split.known(modelData) : 0
            readonly property bool target: view.split.targets.indexOf(modelData) >= 0
            readonly property bool source: view.split.source === modelData
            readonly property bool returning: view.split.stage === "returning"

            x: 16
            y: view.laneY(index) + (46 + index * (view.rowHeight + 8) - view.laneY(index)) * view.settled
            width: view.width - 32
            height: view.laneHeight + (view.rowHeight - view.laneHeight) * view.settled
            radius: theme.radius
            color: "#151518"
            border.width: 1
            border.color: source ? Qt.rgba(hue.r, hue.g, hue.b, 0.6) : "#222227"

            Rectangle {
                anchors.left: parent.left
                anchors.leftMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: Math.max(6, parent.height - 2 * Math.max(8, theme.radius))
                radius: 1.5
                color: lane.hue
                opacity: lane.known > 0 || lane.target ? 1 : 0.35
            }
            RowLayout {
                anchors.left: parent.left
                anchors.leftMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                width: 230
                spacing: 8
                Label {
                    text: (lane.index + 1).toLocaleString(Qt.locale(), "f", 0)
                    color: "#6c6c75"
                    font.features: { "tnum": 1 }
                }
                Label {
                    text: win.stemLabel(lane.modelData)
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    opacity: lane.known > 0 || lane.target ? 1 : 0.5
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                    font.pixelSize: 12
                    color: win.dim
                    // Nobody should take the plain line for the sound itself.
                    text: view.opening ? "" : lane.source ? qsTr("guitar and piano still in it")
                        : lane.known === 0 && lane.target ? qsTr("being found")
                        : lane.known === 0 && view.split.source === "song" ? qsTr("comes next") : ""
                }
            }

            Item {
                x: view.waveX - 16
                width: lane.known === 2 || !lane.target ? view.waveWidth : view.lineX - view.waveX
                height: parent.height
                clip: true
                WaveItem {
                    width: view.waveWidth
                    height: parent.height
                    split: view.split
                    name: lane.modelData
                    color: lane.hue
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: lane.target ? parent.width : 0
                    height: 2
                    visible: lane.known === 0
                    color: lane.hue
                    opacity: 0.45
                }
            }
            // Still on its way back, or already gone through.
            Rectangle {
                readonly property real done: view.lineX - view.waveX
                visible: lane.returning || lane.source
                x: view.waveX - 16 + (lane.returning ? done : 0)
                width: lane.returning ? view.waveWidth - done : done
                height: parent.height - 2
                anchors.verticalCenter: parent.verticalCenter
                color: lane.color
                opacity: 0.6
            }
            // Where this stem's strand comes in.
            Rectangle {
                visible: lane.target && view.split.stage === "splitting"
                x: view.lineX - 16 - 1
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: parent.height - 8
                radius: 1.5
                color: lane.hue
            }
        }
    }

    StrandItem {
        id: strands
        readonly property bool second: view.split.source === "other"
        // From the place itself, in lanes that are all the same height.
        function center(name) { return view.laneY(view.split.stems.indexOf(name)) + view.laneHeight / 2 }
        x: 0
        width: view.waveX + view.waveWidth
        height: parent.height
        visible: view.split.stage === "splitting"
        at: view.lineX
        from: second ? center("other") : view.songY + view.songHeight - 2
        to: visible && view.height > 0 ? view.split.targets.map(center) : []
        colors: view.split.targets.map(win.stemColor).map(color => Qt.color(color))
        flow: view.flow
    }

    // The line, over the song or the stem that's being taken apart, or over
    // everything that's on its way.
    Rectangle {
        id: line
        readonly property bool returning: view.split.stage === "returning"
        readonly property int sourceLane: view.split.stems.indexOf(view.split.source)
        visible: view.split.stage === "splitting" || view.split.stage === "sending" || returning
        x: view.lineX - 1
        y: returning ? view.lanesY : sourceLane >= 0 ? view.laneY(sourceLane) : view.songY
        width: 2
        height: returning ? view.laneY(view.count - 1) + view.laneHeight - view.lanesY : sourceLane >= 0 ? view.laneHeight : view.songHeight
        color: "white"
        Rectangle {
            anchors.centerIn: parent
            width: 12
            height: parent.height
            radius: 6
            color: theme.accent
            opacity: 0.3
        }
    }
}
