import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1100
    height: 720
    minimumWidth: 720
    minimumHeight: 480
    visible: true
    title: mixer.title.length > 0 ? mixer.title + " — Stems" : "Stems"
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    readonly property color panel: "#17171a"
    readonly property color line: "#26262b"
    readonly property color dim: "#8a8a93"
    property bool helpVisible: false
    // Watching a split while a song is open.
    property bool splitOpen: false
    Connections {
        target: backend.split
        function onJobChanged() { if (!backend.split.running) win.splitOpen = false }
    }

    // The stretch of the song the waveforms and the sections show: the
    // whole song, unless zoomed in to viewLength seconds from viewStart.
    property real viewStart: 0
    property real viewLength: 0
    readonly property real viewSpan: viewLength > 0 ? viewLength : Math.max(0.01, mixer.duration)
    readonly property bool zoomed: viewLength > 0
    // Closest zoom: two seconds across the window, about a bar at 120 BPM.
    readonly property real minView: 2

    function timeToX(seconds, width) { return (seconds - viewStart) / viewSpan * width }
    function xToTime(x, width) { return viewStart + x / Math.max(1, width) * viewSpan }

    function setView(start, length) {
        const duration = mixer.duration
        if (duration <= 0 || length <= 0 || length >= duration) {
            viewStart = 0
            viewLength = 0
            return
        }
        length = Math.max(minView, length)
        viewLength = length
        viewStart = Math.max(0, Math.min(duration - length, start))
    }

    // Zooms by factor (below 1 is closer) around a moment in the song: the
    // playhead, unless one is given, and only while it's in view.
    function zoomBy(factor, around) {
        let at = around === undefined ? mixer.position : around
        if (at < viewStart || at > viewStart + viewSpan)
            at = viewStart + viewSpan / 2
        const fraction = (at - viewStart) / viewSpan
        const length = viewSpan * factor
        setView(at - fraction * length, length)
    }

    function panBy(seconds) {
        if (zoomed)
            setView(viewStart + seconds, viewLength)
    }

    // Z: in to the section that's playing, or back out to the whole song.
    function zoomToSection() {
        if (zoomed) {
            setView(0, 0)
            return
        }
        const list = mixer.sections
        for (let i = 0; i < list.length; ++i) {
            if (mixer.position >= list[i].start && mixer.position < list[i].end) {
                setView(list[i].start, list[i].end - list[i].start)
                return
            }
        }
        zoomBy(0.125)
    }

    // A new song starts with the whole of it in view.
    Connections {
        target: mixer
        function onLoadedChanged() { win.setView(0, 0) }
        // Zoomed in, the view pages along with the playhead.
        function onPositionChanged() {
            if (!win.zoomed)
                return
            const at = mixer.position
            if (at < win.viewStart || at > win.viewStart + win.viewSpan)
                win.setView(at - win.viewSpan * 0.1, win.viewLength)
        }
    }

    // Fixed hues, one per stem, so the guitar is the same orange in every
    // song and every theme.
    function stemColor(name) {
        switch (name) {
        case "vocals": return "#ef6f9a"
        case "drums": return "#e8c547"
        case "bass": return "#4f9cf0"
        case "guitar": return "#f2763a"
        case "guitar-left": return "#f2763a"
        case "guitar-center": return "#f59f5c"
        case "guitar-right": return "#d9573f"
        case "piano": return "#3fc6b4"
        case "other": return "#a98bf0"
        }
        return theme.accent
    }
    // How many recent songs fit on the start screen, up to 9.
    property int recentShown: 0

    function stemLabel(name) {
        switch (name) {
        case "vocals": return qsTr("Vocals")
        case "drums": return qsTr("Drums")
        case "bass": return qsTr("Bass")
        case "guitar": return qsTr("Guitar")
        case "guitar-left": return qsTr("Guitar left")
        case "guitar-center": return qsTr("Guitar center")
        case "guitar-right": return qsTr("Guitar right")
        case "piano": return qsTr("Piano")
        case "other": return qsTr("Other")
        }
        return name
    }

    function sectionLabel(kind) {
        switch (kind) {
        case "intro": return qsTr("Intro")
        case "verse": return qsTr("Verse")
        case "prechorus": return qsTr("Pre-chorus")
        case "chorus": return qsTr("Chorus")
        case "bridge": return qsTr("Bridge")
        case "instrumental": return qsTr("Instrumental")
        case "outro": return qsTr("Outro")
        }
        return kind
    }

    // "Verse 2" when there's more than one verse.
    function sectionName(index) {
        const list = mixer.sections
        const kind = list[index].kind
        let nth = 0, total = 0
        for (let k = 0; k < list.length; ++k) {
            if (list[k].kind === kind) {
                ++total
                if (k <= index)
                    ++nth
            }
        }
        return total > 1 ? qsTr("%1 %2").arg(sectionLabel(kind)).arg(nth.toLocaleString(Qt.locale(), "f", 0))
                         : sectionLabel(kind)
    }

    // Fixed hues, so a chorus looks like a chorus whatever the theme.
    function sectionColor(kind) {
        switch (kind) {
        case "verse": return "#5b8def"
        case "prechorus": return "#3fb8af"
        case "chorus": return "#f0a830"
        case "bridge": return "#b07cf0"
        case "instrumental": return "#5cbf6a"
        }
        return "#8a8a93"
    }

    function clock(seconds) {
        translator.language
        const total = Math.max(0, Math.floor(seconds))
        const s = total % 60
        return Number(Math.floor(total / 60)).toLocaleString(Qt.locale(), "f", 0) + ":"
            + (s < 10 ? Number(0).toLocaleString(Qt.locale(), "f", 0) : "")
            + Number(s).toLocaleString(Qt.locale(), "f", 0)
    }

    // Cents as the language writes numbers, signed: "+20 ¢", "−5 ¢", "0 ¢".
    function centsLabel(cents) {
        translator.language
        const number = Math.abs(cents).toLocaleString(Qt.locale(), "f", 0)
        return (cents > 0 ? "+" : cents < 0 ? "−" : "") + number + " ¢"
    }

    function quit() {
        if (backend.busy)
            quitDialog.open()
        else
            Qt.quit()
    }

    onClosing: (close) => {
        if (backend.busy) {
            close.accepted = false
            quitDialog.open()
        }
    }

    // Every key works from anywhere in the window.
    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: win.quit() }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut
        onActivated: stalledDialog.visible ? backend.dropStalled()
                     : askDialog.visible ? askDialog.reject()
                     : settingsDialog.visible ? settingsDialog.close() : linkDialog.visible ? linkDialog.close() : win.helpVisible ? win.helpVisible = false
                     : win.splitOpen && splitPicture.over ? win.splitOpen = false
                     : backend.error.length > 0 ? backend.dismissError() : backend.cancel() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; onActivated: mixer.loaded ? mixer.togglePlay() : backend.open() }
    Shortcut { sequences: ["O", StandardKey.Open]; context: Qt.ApplicationShortcut; onActivated: backend.open() }
    Shortcut { sequences: [StandardKey.Paste]; context: Qt.ApplicationShortcut; enabled: !linkDialog.visible && !settingsDialog.visible; onActivated: backend.pasteLink() }
    Shortcut { sequence: "L"; context: Qt.ApplicationShortcut; enabled: !linkDialog.visible; onActivated: linkDialog.show() }
    Shortcut { sequences: ["E", "Ctrl+E"]; context: Qt.ApplicationShortcut; enabled: mixer.loaded; onActivated: backend.exportMix() }
    Shortcut { sequence: "G"; context: Qt.ApplicationShortcut; enabled: mixer.loaded; onActivated: backend.toggleGuitars() }
    Shortcut { sequence: "F"; context: Qt.ApplicationShortcut; onActivated: backend.showFolder() }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; onActivated: recentMenu.toggle() }
    Shortcut { sequence: "I"; context: Qt.ApplicationShortcut; enabled: !backend.canSplit; onActivated: backend.installEngine() }
    Shortcut { sequence: "T"; context: Qt.ApplicationShortcut; onActivated: backend.switchStems(!backend.sixStems) }
    Shortcut { sequences: [",", "Ctrl+,"]; context: Qt.ApplicationShortcut; onActivated: settingsDialog.open() }
    Shortcut { sequences: ["Up", "K"]; context: Qt.ApplicationShortcut; onActivated: mixer.selected = mixer.selected - 1 }
    Shortcut { sequences: ["Down", "J"]; context: Qt.ApplicationShortcut; onActivated: mixer.selected = mixer.selected + 1 }
    Shortcut { sequence: "M"; context: Qt.ApplicationShortcut; onActivated: mixer.toggleMute(mixer.selected) }
    Shortcut { sequence: "S"; context: Qt.ApplicationShortcut; onActivated: mixer.toggleSolo(mixer.selected) }
    Shortcut { sequences: ["+", "="]; context: Qt.ApplicationShortcut; onActivated: mixer.nudgeVolume(mixer.selected, 0.1) }
    Shortcut { sequence: "-"; context: Qt.ApplicationShortcut; onActivated: mixer.nudgeVolume(mixer.selected, -0.1) }
    Shortcut { sequence: "0"; context: Qt.ApplicationShortcut; onActivated: mixer.resetMix() }
    Shortcut { sequence: "]"; context: Qt.ApplicationShortcut; onActivated: mixer.nudgeCents(10) }
    Shortcut { sequence: "["; context: Qt.ApplicationShortcut; onActivated: mixer.nudgeCents(-10) }
    Shortcut { sequence: "}"; context: Qt.ApplicationShortcut; onActivated: mixer.nudgeCents(1) }
    Shortcut { sequence: "{"; context: Qt.ApplicationShortcut; onActivated: mixer.nudgeCents(-1) }
    Shortcut { sequence: "\\"; context: Qt.ApplicationShortcut; onActivated: mixer.setCents(0) }
    Shortcut { sequence: "Left"; context: Qt.ApplicationShortcut; onActivated: mixer.skip(-5) }
    Shortcut { sequence: "Right"; context: Qt.ApplicationShortcut; onActivated: mixer.skip(5) }
    Shortcut { sequence: "Shift+Left"; context: Qt.ApplicationShortcut; onActivated: mixer.skip(-30) }
    Shortcut { sequence: "Shift+Right"; context: Qt.ApplicationShortcut; onActivated: mixer.skip(30) }
    Shortcut { sequence: "Ctrl+Left"; context: Qt.ApplicationShortcut; onActivated: mixer.previousSection() }
    Shortcut { sequence: "Ctrl+Right"; context: Qt.ApplicationShortcut; onActivated: mixer.nextSection() }
    Shortcut { sequence: "Home"; context: Qt.ApplicationShortcut; onActivated: mixer.toStart() }
    Shortcut { sequences: ["Ctrl+=", "Ctrl++"]; context: Qt.ApplicationShortcut; enabled: mixer.loaded; onActivated: win.zoomBy(0.5) }
    Shortcut { sequence: "Ctrl+-"; context: Qt.ApplicationShortcut; enabled: mixer.loaded; onActivated: win.zoomBy(2) }
    Shortcut { sequence: "Ctrl+0"; context: Qt.ApplicationShortcut; enabled: mixer.loaded; onActivated: win.setView(0, 0) }
    Shortcut { sequence: "Z"; context: Qt.ApplicationShortcut; enabled: mixer.loaded; onActivated: win.zoomToSection() }
    Shortcut { sequence: "B"; context: Qt.ApplicationShortcut; autoRepeat: false; onActivated: mixer.tap() }
    Shortcut { sequence: "Shift+B"; context: Qt.ApplicationShortcut; onActivated: mixer.clearTap() }
    Shortcut { sequence: "C"; context: Qt.ApplicationShortcut; onActivated: mixer.toggleCountIn() }
    Shortcut { sequences: [StandardKey.Undo]; context: Qt.ApplicationShortcut; onActivated: mixer.undo() }
    Shortcut { sequences: [StandardKey.Redo, "Ctrl+Shift+Z"]; context: Qt.ApplicationShortcut; onActivated: mixer.redo() }
    Repeater {
        model: 8
        Item {
            Shortcut { sequence: String(index + 1); context: Qt.ApplicationShortcut; enabled: mixer.loaded; onActivated: mixer.toggleMute(index) }
            Shortcut { sequence: "Ctrl+" + (index + 1); context: Qt.ApplicationShortcut; onActivated: mixer.toggleSolo(index) }
        }
    }

    // With nothing open, 1 – 9 open the recent songs listed on the start screen.
    Repeater {
        model: 9
        Item {
            Shortcut { sequence: String(index + 1); context: Qt.ApplicationShortcut
                enabled: !mixer.loaded && !mixer.loading && !backend.busy && index < win.recentShown
                onActivated: backend.openRecent(index) }
        }
    }

    // A recent song's name, with the artist folder it's filed under.
    function recentLabel(entry) {
        return entry.artist.length > 0 ? qsTr("%1 — %2").arg(entry.title).arg(entry.artist) : entry.title
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        id: root
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        DropArea {
            id: drop
            anchors.fill: parent
            keys: ["text/uri-list"]
            onDropped: (event) => { if (event.urls.length > 0) backend.openUrl(event.urls[0]) }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Header: the song, the model choice, and the file actions.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 64
                color: win.panel

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 20
                    anchors.rightMargin: 12
                    spacing: 8

                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 120
                        text: mixer.loaded ? mixer.title : backend.busy && backend.song.length > 0 ? backend.song : qsTr("Stems")
                        font.pixelSize: 20
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }

                    Label {
                        // Room for the job's pill, when there is one.
                        visible: !jobPill.visible
                        text: qsTr("Split into")
                        color: win.dim
                    }
                    Row {
                        spacing: 6
                        Repeater {
                            model: [false, true]
                            delegate: ChipButton {
                                required property bool modelData
                                active: backend.sixStems === modelData
                                text: modelData ? qsTr("6 stems") : qsTr("4 stems")
                                onClicked: backend.switchStems(modelData)
                                ToolTip.visible: hovered
                                ToolTip.delay: 600
                                ToolTip.text: modelData ? qsTr("Vocals, drums, bass, guitar, piano, other") + " · " + backend.sixStemModel
                                                        : qsTr("Vocals, drums, bass, other") + " · " + backend.fourStemModel
                            }
                        }
                    }

                    // A split or download running behind the song that's
                    // open: how far along, how many wait after it, and a
                    // way to stop them.
                    Rectangle {
                        id: jobPill
                        objectName: "jobPill"
                        visible: backend.busy && mixer.loaded
                        Layout.preferredWidth: Math.min(200, jobRow.implicitWidth + 20)
                        Layout.preferredHeight: 32
                        radius: Math.min(16, theme.radius + 8)
                        color: "#1f1f24"
                        border.color: win.line
                        RowLayout {
                            id: jobRow
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 4
                            spacing: 8
                            // The full view in small: a strand for each stem.
                            Item {
                                Layout.preferredWidth: 40
                                Layout.preferredHeight: 20
                                visible: backend.split.running
                                Repeater {
                                    model: backend.split.stems
                                    delegate: Rectangle {
                                        required property int index
                                        required property string modelData
                                        y: (index + 0.5) * 20 / backend.split.stems.length - 1
                                        width: 40
                                        height: 2
                                        radius: 1
                                        color: "#34343b"
                                        Rectangle {
                                            width: Math.max(2, parent.width * backend.split.overall)
                                            height: 2
                                            radius: 1
                                            color: win.stemColor(parent.modelData)
                                        }
                                    }
                                }
                            }
                            ProgressBar {
                                Layout.preferredWidth: 40
                                visible: !backend.split.running
                                indeterminate: backend.progress < 0
                                value: Math.max(0, backend.progress)
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.maximumWidth: 110
                                elide: Text.ElideRight
                                font.pixelSize: 13
                                text: backend.queued > 0 ? qsTr("%1 (+%2)").arg(backend.song).arg(backend.queued.toLocaleString(Qt.locale(), "f", 0))
                                                         : backend.song
                            }
                            ToolButton {
                                text: "✕"
                                font.pixelSize: 12
                                implicitWidth: 26
                                implicitHeight: 26
                                onClicked: backend.cancel()
                            }
                        }
                        HoverHandler { id: jobHover; cursorShape: backend.split.running ? Qt.PointingHandCursor : Qt.ArrowCursor }
                        TapHandler { enabled: backend.split.running; onTapped: win.splitOpen = !win.splitOpen }
                        ToolTip.visible: jobHover.hovered
                        ToolTip.delay: 400
                        ToolTip.text: (backend.status + (backend.progress >= 0 ? " " + Math.round(backend.progress * 100).toLocaleString(Qt.locale(), "f", 0) + "%" : ""))
                                      + "\n" + (backend.queued > 0 ? qsTr("%n more waiting. Esc stops them all.", "", backend.queued)
                                                                    : qsTr("Keeps going while you play. Esc stops it."))
                                      + (backend.split.running ? "\n" + qsTr("Click to watch it.") : "")
                    }

                    ToolSeparator {}

                    Button {
                        text: qsTr("Open")
                        flat: true
                        onClicked: backend.open()
                    }
                    Button {
                        id: recentButton
                        text: qsTr("Recent")
                        flat: true
                        enabled: backend.recent.length > 0
                        onClicked: recentMenu.toggle()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Open a song you had open lately (R)")

                        Menu {
                            id: recentMenu
                            y: recentButton.height
                            width: Math.min(win.width - 48, 460)
                            // A flat panel: Material's own is see-through offscreen.
                            background: Rectangle {
                                implicitWidth: 200
                                radius: theme.radius
                                color: win.panel
                                border.color: win.line
                            }

                            function toggle() {
                                if (visible)
                                    close()
                                else if (backend.recent.length > 0)
                                    open()
                            }

                            Instantiator {
                                model: backend.recent
                                delegate: MenuItem {
                                    required property var modelData
                                    required property int index
                                    text: win.recentLabel(modelData)
                                    font.weight: modelData.folder === mixer.folder ? Font.DemiBold : Font.Normal
                                    onTriggered: backend.openRecent(index)
                                }
                                onObjectAdded: (index, object) => recentMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => recentMenu.removeItem(object)
                            }
                            MenuSeparator {}
                            MenuItem {
                                text: qsTr("Clear the list")
                                onTriggered: backend.clearRecent()
                            }
                        }
                    }
                    Button {
                        text: qsTr("Link")
                        flat: true
                        onClicked: linkDialog.show()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Split a song from a YouTube link (L)")
                    }
                    Button {
                        text: qsTr("Split again")
                        flat: true
                        visible: mixer.loaded && backend.source.length > 0
                        onClicked: backend.resplit()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Split this song again, into 4 or 6 stems")
                    }
                    Button {
                        text: qsTr("Export mix")
                        flat: true
                        enabled: mixer.loaded
                        onClicked: backend.exportMix()
                    }
                    Button {
                        text: qsTr("Folder")
                        flat: true
                        onClicked: backend.showFolder()
                    }
                    Button {
                        text: "⚙"
                        font.pixelSize: 18
                        flat: true
                        onClicked: settingsDialog.open()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Settings (,)")
                    }
                    Button {
                        text: "?"
                        flat: true
                        onClicked: win.helpVisible = true
                    }
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: win.line }
            }

            // The middle: whatever the app is doing right now.
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                // Nothing open yet.
                ColumnLayout {
                    id: startScreen
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 64, 520)
                    spacing: 18
                    visible: !mixer.loaded && !mixer.loading && !backend.busy

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 200
                        radius: theme.radius
                        color: drop.containsDrag ? Qt.rgba(Material.accent.r, Material.accent.g, Material.accent.b, 0.08) : "transparent"
                        border.width: 2
                        border.color: drop.containsDrag ? theme.accent : win.line

                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 10
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("Drop a song here")
                                font.pixelSize: 22
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("or press O to choose one")
                                color: win.dim
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("or paste a YouTube link with Ctrl+V")
                                color: win.dim
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.open()
                        }
                    }

                    Label {
                        id: storageNote
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        color: win.dim
                        text: qsTr("Stems are saved in %1, so a song only has to be split once.").arg(backend.stemsRoot)
                    }

                    // The songs open lately, one key each.
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        spacing: 2
                        id: recentList
                        visible: win.recentShown > 0

                        // Rows of 38 px in what's left of the middle once the
                        // drop box, the note, the Demucs panel and this
                        // heading have their room.
                        readonly property int fits: Math.floor((startScreen.parent.height - 40 - 200 - 18
                            - storageNote.implicitHeight - 18 - (enginePanel.visible ? enginePanel.implicitHeight + 18 : 0)
                            - 6 - 30) / 38)
                        Binding { target: win; property: "recentShown"; value: Math.max(0, Math.min(9, backend.recent.length, recentList.fits)) }

                        Label {
                            Layout.bottomMargin: 4
                            text: qsTr("Recent")
                            font.weight: Font.DemiBold
                        }
                        Repeater {
                            model: backend.recent.slice(0, win.recentShown)
                            delegate: ItemDelegate {
                                id: recentRow
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                implicitHeight: 36
                                leftPadding: 10
                                rightPadding: 10
                                onClicked: backend.openRecent(index)
                                background: Rectangle {
                                    radius: theme.radius
                                    color: recentRow.hovered ? win.panel : "transparent"
                                }
                                contentItem: RowLayout {
                                    spacing: 12
                                    Label {
                                        Layout.preferredWidth: 14
                                        text: (recentRow.index + 1).toLocaleString(Qt.locale(), "f", 0)
                                        color: theme.accent
                                        font.weight: Font.DemiBold
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: recentRow.modelData.title
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        Layout.maximumWidth: 180
                                        text: recentRow.modelData.artist
                                        color: win.dim
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }
                    }

                    // With no model for this many stems, say so and offer Demucs.
                    Rectangle {
                        id: enginePanel
                        Layout.fillWidth: true
                        Layout.preferredHeight: engineColumn.implicitHeight + 40
                        implicitHeight: engineColumn.implicitHeight + 40
                        visible: !backend.canSplit
                        radius: theme.radius
                        color: win.panel
                        border.color: win.line

                        ColumnLayout {
                            id: engineColumn
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 10
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Demucs isn't installed")
                                font.weight: Font.DemiBold
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                color: win.dim
                                text: qsTr("Stems uses Demucs to split songs. It installs into your home folder with uv and runs on the CPU.")
                            }
                            ChipButton {
                                active: true
                                implicitHeight: 36
                                text: qsTr("Install Demucs (I)")
                                onClicked: backend.installEngine()
                            }
                        }
                    }
                }

                // Installing, or decoding a song that was split before.
                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 64, 520)
                    spacing: 14
                    visible: !splitPicture.visible && ((backend.busy && !mixer.loaded) || mixer.loading)

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        font.pixelSize: 18
                        text: mixer.loading ? qsTr("Loading the stems…") : backend.status
                    }
                    ProgressBar {
                        Layout.fillWidth: true
                        indeterminate: mixer.loading || backend.progress < 0
                        value: Math.max(0, backend.progress)
                    }
                    Button {
                        Layout.alignment: Qt.AlignHCenter
                        flat: true
                        visible: backend.busy && !mixer.loading
                        text: qsTr("Cancel (Esc)")
                        onClicked: backend.cancel()
                    }
                }

                // The song's sections, lined up over the waveforms they
                // divide (each row's waveform starts 258 px in and ends
                // 10 px short of its right edge).
                Item {
                    id: sectionStrip
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 16 + 258
                    anchors.rightMargin: 16 + 10
                    anchors.topMargin: 12
                    height: 26
                    visible: mixer.loaded
                    clip: true

                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: mixer.sections.length === 0
                        text: mixer.findingSections ? qsTr("Finding the verses and choruses…") : qsTr("No sections found")
                        color: win.dim
                        font.pixelSize: 12
                    }

                    Repeater {
                        model: mixer.sections
                        delegate: Rectangle {
                            id: section
                            required property var modelData
                            required property int index
                            readonly property bool current: mixer.position >= modelData.start && mixer.position < modelData.end
                            readonly property color hue: win.sectionColor(modelData.kind)
                            x: win.timeToX(modelData.start, sectionStrip.width)
                            width: Math.max(2, (modelData.end - modelData.start) / win.viewSpan * sectionStrip.width - 2)
                            height: sectionStrip.height
                            radius: Math.min(4, theme.radius)
                            color: Qt.rgba(hue.r, hue.g, hue.b, current ? 0.5 : sectionHover.hovered ? 0.36 : 0.24)
                            border.width: current ? 1 : 0
                            border.color: hue

                            Label {
                                anchors.fill: parent
                                // Zoomed in, a section that began off to the
                                // left keeps its name in view.
                                anchors.leftMargin: Math.max(6, 6 - section.x)
                                anchors.rightMargin: 4
                                verticalAlignment: Text.AlignVCenter
                                text: win.sectionName(section.index)
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                font.weight: section.current ? Font.DemiBold : Font.Normal
                                color: "#e6e6ea"
                            }
                            HoverHandler { id: sectionHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler {
                                onTapped: mixer.jumpTo(section.modelData.start)
                                onDoubleTapped: win.setView(section.modelData.start, section.modelData.end - section.modelData.start)
                            }
                            ToolTip.visible: sectionHover.hovered
                            ToolTip.delay: 400
                            ToolTip.text: qsTr("%1, %2 – %3. Click to play from here (Ctrl+← →), double-click to zoom in on it (Z).")
                                              .arg(win.sectionName(section.index))
                                              .arg(win.clock(section.modelData.start))
                                              .arg(win.clock(section.modelData.end))
                        }
                    }
                }

                // The mixer: one row per stem.
                ListView {
                    id: tracks
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.top: sectionStrip.bottom
                    anchors.margins: 16
                    anchors.topMargin: 8
                    visible: mixer.loaded
                    model: mixer
                    spacing: 8
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    currentIndex: mixer.selected
                    delegate: TrackRow {
                        width: tracks.width
                        height: Math.max(72, Math.min(130, (tracks.height - 8 * (tracks.count - 1)) / Math.max(1, tracks.count)))
                        label: win.stemLabel(name)
                    }
                }

                // The count-in, beat by beat, over the stems.
                Rectangle {
                    anchors.centerIn: parent
                    width: 160
                    height: 160
                    radius: width / 2
                    color: Qt.rgba(0.055, 0.055, 0.063, 0.85)
                    border.width: 3
                    border.color: theme.accent
                    visible: mixer.countBeat > 0
                    Label {
                        anchors.centerIn: parent
                        text: mixer.countBeat.toLocaleString(Qt.locale(), "f", 0)
                        font.pixelSize: 84
                        font.weight: Font.Bold
                        color: theme.accent
                    }
                }

                // A split, unless a song is open: then the pill in the
                // header brings it up.
                SplitPicture {
                    id: splitPicture
                    objectName: "splitPicture"
                    anchors.fill: parent
                    visible: backend.split.running && (!mixer.loaded || win.splitOpen || backend.split.stage === "opening")
                    over: mixer.loaded && backend.split.stage !== "opening"
                    reserve: transportBar.visible ? 0 : transportBar.Layout.preferredHeight
                    onClosed: win.splitOpen = false
                }
            }

            // Transport.
            Rectangle {
                id: transportBar
                Layout.fillWidth: true
                Layout.preferredHeight: 64
                color: win.panel
                visible: mixer.loaded
                Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: win.line }

                RowLayout {
                    id: transport
                    // Narrow windows drop the labels and dividers, so the
                    // scrubber keeps its room.
                    readonly property bool roomy: width >= 900
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 20
                    spacing: roomy ? 14 : 8

                    // Back to the beginning: a bar and a triangle pointing left.
                    AbstractButton {
                        id: toStartButton
                        Layout.preferredWidth: 36
                        Layout.preferredHeight: 36
                        focusPolicy: Qt.NoFocus
                        hoverEnabled: true
                        onClicked: mixer.toStart()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Back to the start (Home)")
                        background: Rectangle {
                            radius: width / 2
                            color: toStartButton.hovered ? "#26262c" : "transparent"
                            border.width: 1
                            border.color: "#34343b"
                        }
                        contentItem: Canvas {
                            property color ink: "#e6e6ea"
                            onInkChanged: requestPaint()
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                ctx.fillStyle = ink
                                const cx = width / 2, cy = height / 2
                                ctx.fillRect(cx - 7, cy - 6, 2.5, 12)
                                ctx.beginPath()
                                ctx.moveTo(cx + 6, cy - 6)
                                ctx.lineTo(cx - 4, cy)
                                ctx.lineTo(cx + 6, cy + 6)
                                ctx.closePath()
                                ctx.fill()
                            }
                        }
                    }

                    AbstractButton {
                        Layout.preferredWidth: 44
                        Layout.preferredHeight: 44
                        focusPolicy: Qt.NoFocus
                        onClicked: mixer.togglePlay()
                        // A true circle, so it keeps its radius whatever the theme.
                        background: Rectangle { radius: width / 2; color: theme.accent }
                        contentItem: Canvas {
                            id: playIcon
                            property bool playing: mixer.playing
                            property color ink: theme.accentForeground
                            onPlayingChanged: requestPaint()
                            onInkChanged: requestPaint()
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                ctx.fillStyle = ink
                                const cx = width / 2, cy = height / 2
                                if (playing) {
                                    ctx.fillRect(cx - 7, cy - 8, 5, 16)
                                    ctx.fillRect(cx + 2, cy - 8, 5, 16)
                                } else {
                                    ctx.beginPath()
                                    ctx.moveTo(cx - 5, cy - 9)
                                    ctx.lineTo(cx + 9, cy)
                                    ctx.lineTo(cx - 5, cy + 9)
                                    ctx.closePath()
                                    ctx.fill()
                                }
                            }
                        }
                    }

                    Label {
                        text: win.clock(mixer.position)
                        font.features: { "tnum": 1 }
                        font.pixelSize: 16
                    }

                    Slider {
                        id: scrubber
                        Layout.fillWidth: true
                        from: 0
                        to: Math.max(0.01, mixer.duration)
                        value: pressed ? value : mixer.position
                        onMoved: mixer.seek(value)

                        // The whole song at a glance: its sections in their
                        // colours, what's still to come dimmed, and a frame
                        // around the part the waveforms show when zoomed.
                        background: Item {
                            x: scrubber.leftPadding
                            y: scrubber.topPadding + scrubber.availableHeight / 2 - height / 2
                            width: scrubber.availableWidth
                            height: 6
                            implicitWidth: 200
                            implicitHeight: 6

                            Rectangle {
                                anchors.fill: parent
                                radius: 3
                                color: "#3a3a42"
                            }
                            Rectangle {
                                width: scrubber.visualPosition * parent.width
                                height: parent.height
                                radius: 3
                                color: theme.accent
                            }
                            Repeater {
                                model: mixer.sections
                                delegate: Rectangle {
                                    required property var modelData
                                    readonly property color hue: win.sectionColor(modelData.kind)
                                    x: modelData.start / Math.max(0.01, mixer.duration) * parent.width
                                    width: Math.max(1, (modelData.end - modelData.start) / Math.max(0.01, mixer.duration) * parent.width - 1)
                                    height: parent.height
                                    color: hue
                                }
                            }
                            Rectangle {
                                x: scrubber.visualPosition * parent.width
                                width: parent.width - x
                                height: parent.height
                                color: "#0e0e10"
                                opacity: 0.55
                            }
                            Rectangle {
                                visible: win.zoomed
                                x: win.viewStart / Math.max(0.01, mixer.duration) * parent.width - 2
                                y: -5
                                width: Math.max(4, win.viewSpan / Math.max(0.01, mixer.duration) * parent.width) + 4
                                height: parent.height + 10
                                radius: 3
                                color: "transparent"
                                border.width: 1.5
                                border.color: "#e6e6ea"
                            }
                        }
                    }

                    Label {
                        text: win.clock(mixer.duration)
                        color: win.dim
                        font.features: { "tnum": 1 }
                        font.pixelSize: 16
                    }

                    Label {
                        visible: mixer.anySolo
                        text: qsTr("Solo")
                        font.weight: Font.DemiBold
                        color: theme.accent
                    }

                    ToolSeparator { visible: transport.roomy }

                    // Tempo, found in the drums or tapped, and the count-in
                    // that follows it.
                    Label {
                        Layout.preferredWidth: 72
                        horizontalAlignment: Text.AlignHCenter
                        text: mixer.bpm > 0 ? qsTr("%1 BPM").arg(Math.round(mixer.bpm).toLocaleString(Qt.locale(), "f", 0))
                                            : qsTr("– BPM")
                        color: mixer.tempoTapped ? theme.accent : mixer.bpm > 0 ? "#e6e6ea" : win.dim
                        font.features: { "tnum": 1 }
                        font.pixelSize: 15
                        font.weight: mixer.tempoTapped ? Font.DemiBold : Font.Normal
                        TapHandler { onDoubleTapped: mixer.clearTap() }
                        HoverHandler { id: tempoHover }
                        ToolTip.visible: tempoHover.hovered
                        ToolTip.delay: 600
                        ToolTip.text: mixer.tempoTapped ? qsTr("Tapped tempo. Double-click or press Shift+B to go back to the drums' tempo.")
                                    : mixer.bpm > 0 ? qsTr("Tempo found in the drums. Tap along to change it.")
                                    : qsTr("No steady tempo found. Tap along to set one.")
                    }
                    ChipButton {
                        text: qsTr("Tap")
                        // On press, not release: that's when the beat is.
                        onPressed: mixer.tap()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Tap along with the beat to set the tempo (B)")
                    }
                    ChipButton {
                        text: qsTr("Count-in")
                        active: mixer.countIn
                        onClicked: mixer.toggleCountIn()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: mixer.bpm > 0 ? qsTr("Click %n beats before the song plays (C)", "", mixer.countInBeats)
                                                    : qsTr("Counting in needs a tempo: tap one first (C)")
                    }

                    ToolSeparator { visible: transport.roomy }

                    // Pitch, in cents, up to a half step either way.
                    Label {
                        visible: transport.roomy
                        text: qsTr("Pitch")
                        color: win.dim
                    }
                    ChipButton {
                        text: "−"
                        enabled: mixer.cents > -100
                        autoRepeat: true
                        onClicked: mixer.nudgeCents(-10)
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Lower the pitch 10 cents ([, or { for 1 cent)")
                    }
                    Label {
                        Layout.preferredWidth: 64
                        horizontalAlignment: Text.AlignHCenter
                        text: win.centsLabel(mixer.cents)
                        color: mixer.cents !== 0 ? theme.accent : "#e6e6ea"
                        font.features: { "tnum": 1 }
                        font.pixelSize: 15
                        font.weight: mixer.cents !== 0 ? Font.DemiBold : Font.Normal
                        TapHandler { onDoubleTapped: mixer.setCents(0) }
                        HoverHandler { id: centsHover }
                        ToolTip.visible: centsHover.hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("100 cents is a half step. Double-click or press \\ to reset.")
                    }
                    ChipButton {
                        text: "+"
                        enabled: mixer.cents < 100
                        autoRepeat: true
                        onClicked: mixer.nudgeCents(10)
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Raise the pitch 10 cents (], or } for 1 cent)")
                    }
                }
            }
        }

        // Errors stay until dismissed; they say what's wrong rather than guess.
        Rectangle {
            id: errorBanner
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: mixer.loaded ? 80 : 20
            width: Math.min(parent.width - 40, errorRow.implicitWidth + 32)
            height: errorRow.implicitHeight + 20
            radius: theme.radius
            visible: backend.error.length > 0
            color: "#3a1d1f"
            border.color: "#6e2a2e"

            RowLayout {
                id: errorRow
                anchors.fill: parent
                anchors.margins: 10
                anchors.leftMargin: 16
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: 760
                    text: backend.error
                    wrapMode: Text.WordWrap
                    color: "#ffd9d9"
                }
                Button {
                    flat: true
                    text: qsTr("Dismiss")
                    onClicked: backend.dismissError()
                }
            }
        }

        // Stems that finished splitting while another song played wait here
        // until they're opened or put off (they're on the Recent list too).
        Rectangle {
            id: readyBanner
            objectName: "readyBanner"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            // Above the transport, and above an error if one is showing.
            anchors.bottomMargin: (mixer.loaded ? 80 : 20) + (errorBanner.visible ? errorBanner.height + 8 : 0)
            width: Math.min(parent.width - 40, readyRow.implicitWidth + 28)
            height: readyRow.implicitHeight + 14
            radius: theme.radius
            visible: backend.readySong.length > 0
            color: win.panel
            border.color: theme.accent
            RowLayout {
                id: readyRow
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 8
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: 420
                    elide: Text.ElideRight
                    text: qsTr("%1 is split and ready.").arg(backend.readySong)
                }
                Button {
                    flat: true
                    highlighted: true
                    text: qsTr("Open it")
                    onClicked: backend.openReady()
                }
                Button {
                    flat: true
                    text: qsTr("Later")
                    onClicked: backend.dismissReady()
                }
            }
        }

        // A newer Stems, until it's installed or put off.
        Rectangle {
            id: updateBanner
            objectName: "updateBanner"
            readonly property var updater: backend.updater
            readonly property string state_: updater.state
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: (mixer.loaded ? 80 : 20) + (errorBanner.visible ? errorBanner.height + 8 : 0)
                                  + (readyBanner.visible ? readyBanner.height + 8 : 0)
            width: Math.min(parent.width - 40, 620)
            height: updateColumn.implicitHeight + 22
            radius: theme.radius
            visible: updater.notice
            color: win.panel
            border.color: theme.accent
            // Clicks on it aren't for what's behind it.
            MouseArea { anchors.fill: parent }
            ColumnLayout {
                id: updateColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 11
                anchors.leftMargin: 16
                spacing: 4
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: updateBanner.state_ === "updating" ? qsTr("Stems %1 is being installed in the terminal.").arg(updateBanner.updater.version)
                        : updateBanner.state_ === "done" ? qsTr("Stems %1 is installed. Restart to use it.").arg(updateBanner.updater.version)
                        : updateBanner.state_ === "failed" ? qsTr("Stems %1 wasn't installed. The one you have still works.").arg(updateBanner.updater.version)
                        : qsTr("Stems %1 is out.").arg(updateBanner.updater.version)
                }
                Label {
                    objectName: "updateNews"
                    Layout.fillWidth: true
                    visible: updateBanner.state_ === "available" && updateBanner.updater.news.length > 0
                    // Written by others, so never read as anything but text.
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: win.height < 600 ? 4 : 8
                    elide: Text.ElideRight
                    color: win.dim
                    text: updateBanner.updater.news.join("\n")
                }
                Label {
                    Layout.fillWidth: true
                    visible: updateBanner.state_ === "failed"
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: win.dim
                    text: qsTr("What went wrong is in %1").arg(updateBanner.updater.log)
                }
                Row {
                    Layout.alignment: Qt.AlignRight
                    spacing: 8
                    Button {
                        flat: true
                        highlighted: true
                        // Not in the middle of a split, a download or an install.
                        enabled: !backend.busy
                        visible: updateBanner.state_ !== "updating"
                        text: updateBanner.state_ === "done" ? qsTr("Restart") : updateBanner.state_ === "failed" ? qsTr("Try again") : qsTr("Update")
                        onClicked: updateBanner.state_ === "done" ? backend.restart() : backend.update()
                    }
                    Button {
                        flat: true
                        text: updateBanner.state_ === "updating" ? qsTr("Dismiss") : qsTr("Later")
                        onClicked: updateBanner.updater.later()
                    }
                    Button {
                        flat: true
                        visible: updateBanner.state_ === "available"
                        text: qsTr("Skip this version")
                        onClicked: updateBanner.updater.skip()
                    }
                }
            }
        }

        // Short confirmations fade on their own.
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.top
            anchors.topMargin: 76
            width: noticeLabel.implicitWidth + 32
            height: noticeLabel.implicitHeight + 16
            radius: theme.radius
            color: theme.accent
            opacity: backend.notice.length > 0 ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 180 } }
            Label {
                id: noticeLabel
                anchors.centerIn: parent
                text: backend.notice
                color: theme.accentForeground
            }
        }

        HelpOverlay {
            anchors.fill: parent
            visible: win.helpVisible
            onClosed: win.helpVisible = false
        }
    }

    // A link to download and split. It starts with the clipboard's link, if
    // there is one, so Enter is often all it takes.
    PanelDialog {
        id: linkDialog
        width: Math.min(win.width - 48, 560)
        title: qsTr("Split a song from a link")
        standardButtons: Dialog.Cancel | Dialog.Ok

        function show() {
            linkField.text = backend.clipboardLink()
            open()
        }

        onOpened: {
            linkField.forceActiveFocus()
            linkField.selectAll()
        }
        onAccepted: backend.openLink(linkField.text)

        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            TextField {
                id: linkField
                Layout.fillWidth: true
                placeholderText: qsTr("YouTube link")
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
                onAccepted: linkDialog.accept()
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: win.dim
                text: qsTr("The audio is saved in %1, then split like any other song.").arg(backend.stemsRoot + "/Downloads")
            }
        }
    }

    // A song that needs a choice first: it has stems already, or the other
    // stem count was picked and it has no split for that yet.
    Connections {
        target: backend
        function onAskChanged() {
            if (backend.askKind !== 0)
                askDialog.open()
            else
                askDialog.close()
        }
    }

    PanelDialog {
        id: askDialog
        objectName: "askDialog"
        readonly property bool choosing: backend.askKind === 1
        readonly property bool has: backend.askHasStems
        width: Math.min(win.width - 48, 560)
        title: choosing ? qsTr("Open %1").arg(backend.askSong)
                        : backend.sixStems ? qsTr("Split %1 into 6 stems?").arg(backend.askSong)
                                           : qsTr("Split %1 into 4 stems?").arg(backend.askSong)
        ColumnLayout {
            width: parent.width
            spacing: 12
            Row {
                visible: askDialog.choosing
                spacing: 6
                Repeater {
                    model: [false, true]
                    delegate: ChipButton {
                        required property bool modelData
                        active: backend.sixStems === modelData
                        text: modelData ? qsTr("6 stems") : qsTr("4 stems")
                        onClicked: backend.sixStems = modelData
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Label.Wrap
                color: win.dim
                text: !askDialog.choosing ? qsTr("This song hasn't been split that way yet.")
                    : askDialog.has ? qsTr("Open the stems you have, or split it again. Splitting again replaces them.")
                                    : qsTr("Vocals, drums, bass and other, or add guitar and piano with 6 stems.")
            }
            Label {
                objectName: "askUpgrade"
                Layout.fillWidth: true
                visible: askDialog.choosing && backend.askUpgrade
                wrapMode: Label.Wrap
                color: theme.accent
                text: (backend.sixStems ? qsTr("These stems were made with %1. Split again for cleaner guitar and piano with %2.")
                                        : qsTr("These stems were made with %1. Split again for cleaner stems with %2."))
                      .arg(backend.askModel).arg(backend.sixStems ? backend.sixStemModel : backend.fourStemModel)
            }
        }
        footer: DialogButtonBox {
            background: null
            padding: 12
            Button {
                text: qsTr("Split again")
                flat: true
                visible: askDialog.has
                DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole
            }
            Button {
                text: askDialog.has ? qsTr("Open") : qsTr("Split")
                flat: true
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        // Set on the dialog: it overwrites its footer's own standardButtons.
        standardButtons: Dialog.Cancel
        onAccepted: has ? backend.openExisting() : backend.splitAgain()
        onDiscarded: {
            backend.splitAgain()
            close()
        }
        // Esc, Cancel or a click outside all leave things as they were.
        onClosed: if (backend.askKind !== 0) backend.dismissAsk()
    }

    // The other computer couldn't take a song. What to do is up to the user:
    // splitting here instead can take very much longer.
    Connections {
        target: backend
        function onStalledChanged() {
            if (backend.stalledSong.length > 0)
                stalledDialog.open()
            else
                stalledDialog.close()
        }
    }

    PanelDialog {
        id: stalledDialog
        objectName: "stalledDialog"
        width: Math.min(win.width - 48, 600)
        closePolicy: Popup.NoAutoClose
        title: qsTr("%1 isn't split yet").arg(backend.stalledSong)
        ColumnLayout {
            width: parent.width
            spacing: 12
            // Selectable, because it can hold a command to run.
            TextEdit {
                Layout.fillWidth: true
                wrapMode: TextEdit.Wrap
                readOnly: true
                selectByMouse: true
                color: "white"
                selectionColor: theme.accent
                selectedTextColor: theme.accentForeground
                font: stalledHint.font
                text: backend.stalledMessage
            }
            Label {
                id: stalledHint
                Layout.fillWidth: true
                wrapMode: Label.Wrap
                color: win.dim
                visible: backend.stalledUnreachable
                text: backend.remoteMac.length > 0
                      ? qsTr("Waking it works when it's asleep or off. If it starts Windows instead, it can't split songs.")
                      : qsTr("With its network address in Settings, Stems can wake it up from here.")
            }
        }
        footer: DialogButtonBox {
            background: null
            padding: 12
            Button {
                text: qsTr("Cancel")
                flat: true
                onClicked: backend.dropStalled()
            }
            Button {
                text: qsTr("Split here instead")
                flat: true
                onClicked: backend.splitStalledHere()
            }
            Button {
                text: qsTr("Update it")
                flat: true
                visible: backend.stalledTooOld
                onClicked: backend.updateRemote()
            }
            Button {
                text: qsTr("Wake it")
                flat: true
                visible: backend.stalledUnreachable && backend.remoteMac.length > 0
                onClicked: backend.wakeStalled()
            }
            Button {
                text: qsTr("Try again")
                flat: true
                onClicked: backend.retryStalled()
            }
        }
    }

    PanelDialog {
        id: settingsDialog
        objectName: "settingsDialog"
        width: Math.min(win.width - 48, 720)
        height: Math.min(implicitHeight, win.height - 48)
        title: qsTr("Settings")
        standardButtons: Dialog.Close
        onAboutToShow: backend.refreshDependencies()

        // Taller than a small window, so it scrolls.
        ScrollView {
            id: settingsScroll
            anchors.fill: parent
            contentWidth: availableWidth
            clip: true
            // Always in sight when there is more below.
            ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded

            ColumnLayout {
                // Room for the scroll bar beside the text.
                width: settingsScroll.availableWidth - 20
                spacing: 8

                Label {
                    text: qsTr("Stems folder")
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Label.Wrap
                    color: win.dim
                    text: qsTr("New splits and downloads go here. Songs split before stay where they are.")
                }
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: backend.stemsRoot
                        elide: Label.ElideMiddle
                    }
                    Button {
                        text: qsTr("Change…")
                        flat: true
                        onClicked: backend.chooseStemsRoot()
                    }
                    Button {
                        text: qsTr("Default")
                        flat: true
                        visible: backend.customStemsRoot
                        onClicked: backend.resetStemsRoot()
                    }
                }

                Label {
                    Layout.topMargin: 12
                    text: qsTr("Split on")
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Label.Wrap
                    color: win.dim
                    text: qsTr("Songs can be split on another computer that has Stems and a better graphics card. It's reached with ssh, and the stems come back here.")
                }
                Row {
                    spacing: 6
                    Repeater {
                        model: [false, true]
                        delegate: ChipButton {
                            required property bool modelData
                            visible: !modelData || backend.remoteHost.length > 0
                            active: backend.splitRemotely === modelData
                            text: modelData ? backend.remoteHost : qsTr("This computer")
                            onClicked: backend.splitRemotely = modelData
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    TextField {
                        id: hostField
                        objectName: "hostField"
                        Layout.fillWidth: true
                        text: backend.remoteHost
                        placeholderText: qsTr("The other computer's ssh name, such as legion")
                        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                        onEditingFinished: {
                            backend.remoteHost = text
                            text = Qt.binding(() => backend.remoteHost)
                        }
                    }
                    Button {
                        text: backend.testingRemote ? qsTr("Testing…") : qsTr("Test")
                        flat: true
                        enabled: hostField.text.length > 0 && !backend.testingRemote
                        onClicked: {
                            backend.remoteHost = hostField.text
                            backend.testRemote()
                        }
                    }
                }
                Repeater {
                    model: backend.remoteSteps
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 14
                        Label {
                            Layout.preferredWidth: 16
                            Layout.alignment: Qt.AlignTop
                            text: modelData.state === "ok" ? "✓" : modelData.state === "failed" ? "✕" : modelData.state === "warning" ? "!" : "–"
                            color: modelData.state === "ok" ? theme.accent : modelData.state === "failed" ? "#ff6b6b"
                                 : modelData.state === "warning" ? "#e8c547" : win.dim
                        }
                        Label {
                            id: stepLabel
                            Layout.preferredWidth: 210
                            Layout.alignment: Qt.AlignTop
                            text: modelData.label
                            wrapMode: Label.Wrap
                        }
                        // Selectable, because it can hold a command to run.
                        TextEdit {
                            Layout.fillWidth: true
                            wrapMode: TextEdit.Wrap
                            readOnly: true
                            selectByMouse: true
                            color: modelData.state === "failed" ? "white" : win.dim
                            selectionColor: theme.accent
                            selectedTextColor: theme.accentForeground
                            font: stepLabel.font
                            text: modelData.detail
                        }
                    }
                }
                ChipButton {
                    visible: backend.remoteTooOld
                    text: qsTr("Update Stems on %1").arg(backend.remoteHost)
                    onClicked: backend.updateRemote()
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: backend.remoteHost.length > 0
                    spacing: 8
                    Label {
                        Layout.preferredWidth: 230
                        wrapMode: Label.Wrap
                        text: qsTr("Its network address, to wake it up")
                    }
                    TextField {
                        id: macField
                        Layout.fillWidth: true
                        text: backend.remoteMac
                        placeholderText: "84:47:09:16:0d:d1"
                        onEditingFinished: {
                            backend.remoteMac = text
                            text = Qt.binding(() => backend.remoteMac)
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: backend.remoteHost.length > 0
                    wrapMode: Label.Wrap
                    color: win.dim
                    text: qsTr("Test fills this in. Wake-on-LAN also has to be on in that computer's BIOS, and it has to be on a cable. A computer that starts Windows can't split songs.")
                }

                Label {
                    Layout.topMargin: 12
                    text: qsTr("4-stem model")
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Label.Wrap
                    color: win.dim
                    text: backend.splitRemotely && !backend.stemFissionThere
                          ? qsTr("%1 doesn't have Stem Fission. Install it in Stems there for much cleaner stems.").arg(backend.remoteHost)
                          : backend.stemFissionThere
                          ? qsTr("Stem Fission makes much cleaner stems than Demucs, and wants an NVIDIA graphics card: v1-Small needs about 4 GB of its memory, v1-Large about 8 GB and roughly ten times as long.")
                          : qsTr("Install Stem Fission under Dependencies for much cleaner stems. It wants an NVIDIA graphics card. Until then, 4-stem splits use Demucs.")
                }
                Row {
                    objectName: "fourStemModelRow"
                    spacing: 6
                    Repeater {
                        model: ["v1-small", "v1-large", "demucs"]
                        delegate: ChipButton {
                            required property string modelData
                            enabled: modelData === "demucs" || backend.stemFissionThere
                            active: modelData === (backend.stemFissionThere ? backend.fourStemChoice : "demucs")
                            text: modelData === "v1-small" ? "Stem Fission v1-Small"
                                : modelData === "v1-large" ? "Stem Fission v1-Large" : "Demucs"
                            onClicked: backend.fourStemChoice = modelData
                        }
                    }
                }

                Label {
                    Layout.topMargin: 12
                    text: qsTr("6-stem model")
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Label.Wrap
                    color: win.dim
                    text: backend.splitRemotely && !backend.roformerThere
                          ? qsTr("%1 doesn't have BS-RoFormer SW. Install it in Stems there for much cleaner guitar and piano stems.").arg(backend.remoteHost)
                          : backend.roformerThere && backend.stemFissionThere
                          ? qsTr("Stem Fission splits the song, then BS-RoFormer SW finds the guitar and piano in what's left: cleaner than BS-RoFormer SW alone. On an NVIDIA graphics card that takes about a minute; without one, much longer than the song. Songs split before keep their stems until you split them again.")
                          : backend.roformerThere
                          ? qsTr("BS-RoFormer SW separates guitar and piano far more cleanly, but a split takes about three times as long as the song. Demucs is quicker. Songs split before keep their stems until you split them again.")
                          : qsTr("Install RoFormer under Dependencies for much cleaner guitar and piano stems. Until then, 6-stem splits use Demucs.")
                }
                Row {
                    objectName: "sixStemModelRow"
                    spacing: 6
                    Repeater {
                        model: [true, false]
                        delegate: ChipButton {
                            required property bool modelData
                            enabled: !modelData || backend.roformerThere
                            active: modelData ? backend.useRoformer && backend.roformerThere
                                              : !backend.useRoformer || !backend.roformerThere
                            text: !modelData ? "Demucs"
                                : backend.stemFissionThere ? "Stem Fission + BS-RoFormer SW" : "BS-RoFormer SW"
                            onClicked: backend.useRoformer = modelData
                        }
                    }
                }

                Label {
                    Layout.topMargin: 12
                    text: qsTr("Count-in")
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Label.Wrap
                    color: win.dim
                    text: qsTr("With Count-in on (C), playing starts with clicks at the song's tempo, and the song comes in on the beat.")
                }
                Row {
                    spacing: 6
                    Repeater {
                        model: [2, 4, 8]
                        delegate: ChipButton {
                            required property int modelData
                            active: mixer.countInBeats === modelData
                            text: qsTr("%n beats", "", modelData)
                            onClicked: mixer.countInBeats = modelData
                        }
                    }
                }

                Label {
                    Layout.topMargin: 12
                    text: qsTr("Motion")
                    font.weight: Font.DemiBold
                }
                Row {
                    spacing: 6
                    Repeater {
                        model: [false, true]
                        delegate: ChipButton {
                            required property bool modelData
                            active: backend.reducedMotion === modelData
                            text: modelData ? qsTr("Reduced") : qsTr("Full")
                            onClicked: backend.reducedMotion = modelData
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Label.Wrap
                    color: win.dim
                    text: qsTr("Reduced shows a split without anything flowing, sliding or fading.")
                }

                Label {
                    Layout.topMargin: 12
                    text: qsTr("Dependencies")
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Label.Wrap
                    color: win.dim
                    text: qsTr("Programs Stems runs. Point at a name to see which copy it uses.")
                }
                Repeater {
                    model: backend.dependencies
                    delegate: RowLayout {
                        required property var modelData
                        readonly property bool found: modelData.path.length > 0
                        Layout.fillWidth: true
                        spacing: 14
                        Label {
                            Layout.preferredWidth: 16
                            text: found ? "✔" : modelData.required ? "✖" : "–"
                            color: found ? theme.accent : modelData.required ? "#ff6b6b" : win.dim
                        }
                        Label {
                            Layout.preferredWidth: 96
                            text: modelData.name
                            font.weight: Font.DemiBold
                            ToolTip.visible: found && nameHover.hovered
                            ToolTip.text: modelData.path
                            HoverHandler { id: nameHover }
                        }
                        Label {
                            Layout.preferredWidth: 96
                            elide: Label.ElideRight
                            text: !found ? qsTr("not installed") : modelData.version.length > 0 ? modelData.version : "…"
                            color: found ? "white" : win.dim
                        }
                        Label {
                            Layout.fillWidth: true
                            elide: Label.ElideRight
                            color: win.dim
                            text: modelData.required ? modelData.purpose : qsTr("%1 (optional)").arg(modelData.purpose)
                        }
                        Button {
                            visible: !found && modelData.install.length === 0
                            text: qsTr("Install")
                            flat: true
                            enabled: !backend.busy
                            onClicked: backend.install(modelData.key)
                        }
                        Label {
                            visible: !found && modelData.install.length > 0
                            text: modelData.install
                            font.family: "monospace"
                            color: win.dim
                        }
                    }
                }

                Label {
                    Layout.topMargin: 12
                    text: qsTr("Updates")
                    font.weight: Font.DemiBold
                }
                RowLayout {
                    id: updateRow
                    readonly property var updater: backend.updater
                    Layout.fillWidth: true
                    spacing: 10
                    // The name and a version number read the same in every language.
                    Label {
                        objectName: "settingsVersion"
                        text: "Stems " + Qt.application.version
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Label.Wrap
                        color: win.dim
                        text: ({
                            checking: qsTr("Checking…"),
                            current: qsTr("This is the newest version."),
                            offline: qsTr("Couldn't check. Is this computer online?"),
                            available: qsTr("Stems %1 is out.").arg(updateRow.updater.version),
                            updating: qsTr("Stems %1 is being installed in the terminal.").arg(updateRow.updater.version),
                            done: qsTr("Stems %1 is installed. Restart to use it.").arg(updateRow.updater.version),
                            failed: qsTr("Stems %1 wasn't installed. The one you have still works.").arg(updateRow.updater.version)
                        })[updateRow.updater.state] || ""
                    }
                    ChipButton {
                        readonly property string state_: updateRow.updater.state
                        enabled: state_ !== "checking" && state_ !== "updating"
                                 && !(backend.busy && ["available", "failed", "done"].includes(state_))
                        text: state_ === "available" ? qsTr("Update") : state_ === "failed" ? qsTr("Try again")
                            : state_ === "done" ? qsTr("Restart") : qsTr("Check now")
                        onClicked: state_ === "available" || state_ === "failed" ? backend.update()
                                 : state_ === "done" ? backend.restart() : updateRow.updater.check()
                    }
                }
                Row {
                    spacing: 6
                    Repeater {
                        model: [true, false]
                        delegate: ChipButton {
                            required property bool modelData
                            active: updateRow.updater.checkAtStart === modelData
                            text: modelData ? qsTr("Check when Stems starts") : qsTr("Only when asked")
                            onClicked: updateRow.updater.checkAtStart = modelData
                        }
                    }
                }
            }
        }
    }

    PanelDialog {
        id: quitDialog
        objectName: "quitDialog"
        modal: true
        title: backend.installing ? qsTr("Stop installing and quit?")
             : backend.downloading ? qsTr("Stop downloading and quit?") : qsTr("Stop splitting and quit?")
        Label {
            text: qsTr("The work so far will be thrown away.")
            color: win.dim
        }
        standardButtons: Dialog.Cancel | Dialog.Ok
        onAccepted: {
            backend.cancel()
            Qt.quit()
        }
    }
}
