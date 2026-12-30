import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One stem: its controls on the left, its waveform on the right, in the
// stem's own colour over the song's sections and beats. Clicking or
// dragging on the waveform seeks; Ctrl+wheel zooms and Shift+wheel scrolls.
Rectangle {
    id: row

    required property int index
    required property string name
    required property bool muted
    required property bool soloed
    required property real volume
    required property bool audible
    required property var peaks
    required property var loudness
    property string label: name

    readonly property bool selected: mixer.selected === index
    readonly property color hue: win.stemColor(name)
    readonly property color wave: audible ? hue : "#4a4a52"

    Material.roundedScale: theme.radius
    radius: theme.radius
    color: selected ? "#1d1d22" : "#151518"
    border.width: 1
    border.color: selected ? Qt.rgba(Material.accent.r, Material.accent.g, Material.accent.b, 0.55) : "#222227"

    TapHandler { onTapped: mixer.selected = row.index }

    // The stem's colour down its left edge, so a lane can be found at a glance.
    Rectangle {
        anchors.left: parent.left
        anchors.leftMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        width: 3
        height: parent.height - 2 * Math.max(8, theme.radius)
        radius: 1.5
        color: row.hue
        opacity: row.audible ? 1 : 0.35
    }

    RowLayout {
        anchors.fill: parent
        // Eight stems in a small window: tighter, so nothing runs over.
        anchors.margins: row.height < 90 ? 5 : 10
        anchors.leftMargin: 14
        spacing: 14

        ColumnLayout {
            Layout.preferredWidth: 230
            Layout.maximumWidth: 230
            Layout.fillHeight: true
            spacing: 4

            RowLayout {
                spacing: 8
                Label {
                    text: (row.index + 1).toLocaleString(Qt.locale(), "f", 0)
                    color: "#6c6c75"
                    font.features: { "tnum": 1 }
                }
                Label {
                    Layout.fillWidth: true
                    text: row.label
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    opacity: row.audible ? 1 : 0.5
                }
                // M and S stay as they are on every mixing desk.
                ChipButton {
                    text: "M"
                    active: row.muted
                    activeColor: "#c2543f"
                    activeText: "white"
                    onClicked: { mixer.selected = row.index; mixer.toggleMute(row.index) }
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("Mute (%1)").arg(row.index + 1)
                }
                ChipButton {
                    text: "S"
                    active: row.soloed
                    onClicked: { mixer.selected = row.index; mixer.toggleSolo(row.index) }
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("Solo (Ctrl+%1)").arg(row.index + 1)
                }
            }

            RowLayout {
                spacing: 6
                Slider {
                    id: volumeSlider
                    Layout.fillWidth: true
                    Layout.preferredHeight: 26
                    from: 0
                    to: 1
                    stepSize: 0.01
                    value: row.volume
                    // Only a finished drag goes on the undo stack, as one step.
                    live: false
                    onMoved: mixer.setVolume(row.index, value)
                    onPressedChanged: if (pressed) mixer.selected = row.index
                }
                Label {
                    Layout.preferredWidth: 38
                    horizontalAlignment: Text.AlignRight
                    text: Math.round((volumeSlider.pressed ? volumeSlider.valueAt(volumeSlider.visualPosition) : row.volume) * 100)
                              .toLocaleString(Qt.locale(), "f", 0) + "%"
                    color: "#8a8a93"
                    font.features: { "tnum": 1 }
                }
                // Several guitars often share this stem: divide them by
                // where they sit in the mix, or put them back together.
                ChipButton {
                    objectName: "guitarsButton"
                    Layout.preferredHeight: 26
                    visible: row.name === "guitar" || row.name === "guitar-left"
                    enabled: !backend.dividingGuitars
                    text: backend.dividingGuitars ? "…" : row.name === "guitar" ? qsTr("Divide") : qsTr("Join")
                    onClicked: backend.toggleGuitars()
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: row.name === "guitar" ? qsTr("Divide into the guitars on the left, center and right (G)")
                                                        : qsTr("Back to one guitar stem (G)")
                }
            }
        }

        Item {
            id: waveArea
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            // Behind the waveform: the sections as faint bands in their
            // colours, and a line on every beat, stronger on every bar. Beat
            // lines show once they're far enough apart to read.
            Canvas {
                id: backdrop
                anchors.fill: parent
                property var sections: mixer.sections
                property var beats: mixer.beatTimes
                property int downbeat: mixer.downbeat
                property real from: win.viewStart
                property real span: win.viewSpan
                onSectionsChanged: requestPaint()
                onBeatsChanged: requestPaint()
                onDownbeatChanged: requestPaint()
                onFromChanged: requestPaint()
                onSpanChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    if (span <= 0)
                        return
                    const scale = width / span
                    if (sections) {
                        ctx.globalAlpha = 0.09
                        for (let i = 0; i < sections.length; ++i) {
                            const x0 = Math.max(0, (sections[i].start - from) * scale)
                            const x1 = Math.min(width, (sections[i].end - from) * scale)
                            if (x1 <= x0)
                                continue
                            ctx.fillStyle = String(win.sectionColor(sections[i].kind))
                            ctx.fillRect(x0, 0, x1 - x0 - 1, height)
                        }
                    }
                    if (!beats || beats.length < 2)
                        return
                    const beatPx = (beats[beats.length - 1] - beats[0]) / (beats.length - 1) * scale
                    const showBeats = beatPx >= 10
                    if (beatPx * 4 < 10)
                        return
                    ctx.fillStyle = "#ffffff"
                    for (let i = 0; i < beats.length; ++i) {
                        const x = (beats[i] - from) * scale
                        if (x < 0 || x > width)
                            continue
                        const bar = ((i - downbeat) % 4 + 4) % 4 === 0
                        if (!bar && !showBeats)
                            continue
                        ctx.globalAlpha = bar ? 0.2 : 0.07
                        ctx.fillRect(Math.round(x), 0, 1, height)
                    }
                }
            }

            // Two layers, as in a DAW: each slice's peak, faint, and its
            // loudness (RMS) solid, so picked notes and strums stand out.
            Canvas {
                id: canvas
                anchors.fill: parent
                property var peaks: row.peaks
                property var loudness: row.loudness
                property color ink: row.wave
                property real from: win.viewStart
                property real span: win.viewSpan
                onPeaksChanged: requestPaint()
                onLoudnessChanged: requestPaint()
                onInkChanged: requestPaint()
                onFromChanged: requestPaint()
                onSpanChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    if (!peaks || peaks.length === 0 || mixer.duration <= 0)
                        return
                    ctx.fillStyle = String(ink)
                    const mid = height / 2
                    const half = (height - 4) / 2
                    const bins = peaks.length
                    const perSecond = bins / mixer.duration
                    const hasLoudness = loudness && loudness.length === bins
                    // Wide bars for the whole song; closer in, thinner ones,
                    // and no wider than a slice of the stem when zoomed far.
                    const step = 2
                    for (let x = 0; x < width; x += step) {
                        // The loudest slice under each column, so peaks don't vanish.
                        const a = Math.floor((from + x / width * span) * perSecond)
                        const b = Math.max(a + 1, Math.floor((from + (x + step) / width * span) * perSecond))
                        if (a >= bins)
                            break
                        let p = 0, l = 0
                        for (let i = Math.max(0, a); i < b && i < bins; ++i) {
                            p = Math.max(p, peaks[i])
                            if (hasLoudness)
                                l = Math.max(l, loudness[i])
                        }
                        const hp = Math.max(1, p * half)
                        if (hasLoudness) {
                            ctx.globalAlpha = 0.38
                            ctx.fillRect(x, mid - hp, step - 0.6, hp * 2)
                            const hl = Math.max(1, Math.min(hp, l * half))
                            ctx.globalAlpha = 1
                            ctx.fillRect(x, mid - hl, step - 0.6, hl * 2)
                        } else {
                            ctx.fillRect(x, mid - hp, step - 0.6, hp * 2)
                        }
                    }
                }
            }

            // What's still to come is dimmed; the playhead sits on the line.
            readonly property real playX: win.timeToX(mixer.position, width)
            Rectangle {
                x: Math.max(0, Math.min(waveArea.width, waveArea.playX))
                width: waveArea.width - x
                height: parent.height
                color: row.color
                opacity: 0.45
            }
            Rectangle {
                visible: waveArea.playX >= 0 && waveArea.playX <= waveArea.width
                x: waveArea.playX - 1
                width: 2
                height: parent.height
                color: "#f2f2f5"
                opacity: 0.85
            }

            MouseArea {
                anchors.fill: parent
                preventStealing: true
                cursorShape: Qt.IBeamCursor
                function seekTo(px) { mixer.seek(Math.max(0, Math.min(mixer.duration, win.xToTime(px, width)))) }
                onPressed: (mouse) => { mixer.selected = row.index; seekTo(mouse.x) }
                onPositionChanged: (mouse) => { if (pressed) seekTo(mouse.x) }
                // Ctrl+wheel zooms around the pointer; Shift+wheel, or a
                // sideways swipe, scrolls. A plain wheel scrolls the stems.
                onWheel: (wheel) => {
                    const dy = wheel.angleDelta.y, dx = wheel.angleDelta.x
                    if (wheel.modifiers & Qt.ControlModifier) {
                        if (dy !== 0)
                            win.zoomBy(dy > 0 ? 0.8 : 1.25, win.xToTime(wheel.x, width))
                    } else if ((wheel.modifiers & Qt.ShiftModifier) || dx !== 0) {
                        const delta = dx !== 0 ? -dx : -dy
                        win.panBy(delta / 120 * win.viewSpan * 0.15)
                    } else {
                        wheel.accepted = false
                    }
                }
            }
        }
    }
}
