import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1100
    height: 760
    minimumWidth: 560
    minimumHeight: 400
    visible: true
    title: backend.currentName !== "" ? backend.currentName + " — Markdown Viewer" : "Markdown Viewer"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property var tree: backend.tree
    readonly property bool hasRoot: backend.rootPath !== ""
    readonly property bool showNavigator: hasRoot && backend.navigatorVisible
    readonly property color muted: Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.38))
    readonly property color paneColor: Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04))
    // Single keys stay with whatever popup is open.
    readonly property bool idle: !help.opened && !fileMenu.opened && !folderMenu.opened && !openMenu.opened
    readonly property int step: 60

    function scrollBy(dy) {
        flick.contentY = Math.max(0, Math.min(flick.contentY + dy, flick.contentHeight - flick.height))
    }
    function selectRow(row) {
        if (row >= 0 && row < tree.count)
            backend.select(row)
    }
    // The context menu for a navigator row, or the open file, at (x, y) in item.
    function showMenu(path, isDir, item, x, y) {
        if (isDir) {
            folderMenu.path = path
            folderMenu.popup(item, x, y)
        } else {
            fileMenu.path = path
            fileMenu.apps = backend.markdownApps()
            fileMenu.popup(item, x, y)
        }
    }
    function showMenuForSelection() {
        const row = tree.current
        if (row >= 0) {
            const item = list.itemAtIndex(row)
            if (item) {
                showMenu(tree.pathAt(row), tree.isDirAt(row), item, 24, item.height)
                return
            }
        }
        if (backend.currentFile !== "")
            showMenu(backend.currentFile, false, flick, 48, 48)
    }

    Shortcut { sequence: "?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: win.idle; onActivated: Qt.quit() }
    Shortcut { sequence: "O"; enabled: win.idle; onActivated: backend.chooseFolder() }
    Shortcut { sequence: "Ctrl+O"; enabled: win.idle; onActivated: backend.chooseFolder() }
    Shortcut { sequence: "Shift+O"; enabled: win.idle; onActivated: backend.chooseFile() }
    Shortcut { sequence: "Ctrl+Shift+O"; enabled: win.idle; onActivated: backend.chooseFile() }
    Shortcut { sequence: "B"; enabled: win.idle && win.hasRoot; onActivated: backend.navigatorVisible = !backend.navigatorVisible }
    Shortcut { sequence: "Ctrl+B"; enabled: win.idle && win.hasRoot; onActivated: backend.navigatorVisible = !backend.navigatorVisible }

    // The navigator.
    Shortcut { sequence: "Up"; enabled: win.idle && win.showNavigator; onActivated: win.selectRow(Math.max(0, tree.current - 1)) }
    Shortcut { sequence: "Down"; enabled: win.idle && win.showNavigator; onActivated: win.selectRow(tree.current + 1) }
    Shortcut {
        sequence: "Right"
        enabled: win.idle && win.showNavigator && tree.isDirAt(tree.current)
        onActivated: tree.isExpanded(tree.current) ? win.selectRow(tree.current + 1) : tree.expand(tree.current)
    }
    Shortcut {
        sequence: "Left"
        enabled: win.idle && win.showNavigator && tree.current >= 0
        onActivated: tree.isExpanded(tree.current) ? tree.collapse(tree.current) : win.selectRow(tree.parentRow(tree.current))
    }
    Shortcut { sequence: "Return"; enabled: win.idle && tree.current >= 0; onActivated: backend.activate(tree.current) }
    Shortcut { sequence: "Menu"; enabled: win.idle; onActivated: win.showMenuForSelection() }
    Shortcut { sequence: "Shift+F10"; enabled: win.idle; onActivated: win.showMenuForSelection() }

    // The document.
    Shortcut { sequence: "J"; enabled: win.idle; onActivated: win.scrollBy(win.step) }
    Shortcut { sequence: "Ctrl+Down"; enabled: win.idle; onActivated: win.scrollBy(win.step) }
    Shortcut { sequence: "K"; enabled: win.idle; onActivated: win.scrollBy(-win.step) }
    Shortcut { sequence: "Ctrl+Up"; enabled: win.idle; onActivated: win.scrollBy(-win.step) }
    Shortcut { sequence: "Space"; enabled: win.idle; onActivated: win.scrollBy(flick.height * 0.9) }
    Shortcut { sequence: "PgDown"; enabled: win.idle; onActivated: win.scrollBy(flick.height * 0.9) }
    Shortcut { sequence: "Shift+Space"; enabled: win.idle; onActivated: win.scrollBy(-flick.height * 0.9) }
    Shortcut { sequence: "PgUp"; enabled: win.idle; onActivated: win.scrollBy(-flick.height * 0.9) }
    Shortcut { sequence: "G"; enabled: win.idle; onActivated: flick.contentY = 0 }
    Shortcut { sequence: "Home"; enabled: win.idle; onActivated: flick.contentY = 0 }
    Shortcut { sequence: "Shift+G"; enabled: win.idle; onActivated: win.scrollBy(flick.contentHeight) }
    Shortcut { sequence: "End"; enabled: win.idle; onActivated: win.scrollBy(flick.contentHeight) }
    Shortcut { sequence: "Alt+Left"; enabled: win.idle && backend.canGoBack; onActivated: backend.back() }
    Shortcut { sequence: "Backspace"; enabled: win.idle && backend.canGoBack; onActivated: backend.back() }
    Shortcut { sequence: "Alt+Right"; enabled: win.idle && backend.canGoForward; onActivated: backend.forward() }
    Shortcut { sequence: "R"; enabled: win.idle; onActivated: backend.reload() }
    Shortcut { sequence: "F5"; enabled: win.idle; onActivated: backend.reload() }
    Shortcut { sequence: "Ctrl+="; onActivated: backend.zoomIn() }
    Shortcut { sequence: "Ctrl++"; onActivated: backend.zoomIn() }
    Shortcut { sequence: "Ctrl+-"; onActivated: backend.zoomOut() }
    Shortcut { sequence: "Ctrl+0"; onActivated: backend.zoomReset() }
    Shortcut { sequences: [StandardKey.Copy]; enabled: viewer.selectedText !== ""; onActivated: viewer.copy() }
    Shortcut { sequences: [StandardKey.SelectAll]; enabled: win.idle; onActivated: viewer.selectAll() }

    // The open file, from anywhere.
    Shortcut { sequence: "E"; enabled: win.idle && backend.currentFile !== ""; onActivated: backend.openWithDefault(backend.currentFile) }
    Shortcut { sequence: "F"; enabled: win.idle && win.hasRoot; onActivated: backend.showInFileManager(backend.currentFile !== "" ? backend.currentFile : backend.rootPath) }

    Connections {
        target: backend
        property real keptY: 0
        function onAboutToRender() { keptY = flick.contentY }
        function onRendered(samePlace) {
            flick.contentY = samePlace ? Math.max(0, Math.min(keptY, flick.contentHeight - flick.height)) : 0
        }
        function onScrollRequested(position) {
            const rect = viewer.positionToRectangle(position)
            flick.contentY = Math.max(0, Math.min(viewer.y + rect.y - 16, flick.contentHeight - flick.height))
        }
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // The navigator: the folder's Markdown files as a tree.
            Rectangle {
                id: navigator
                objectName: "navigator"
                visible: win.showNavigator
                Layout.preferredWidth: backend.navigatorWidth
                Layout.fillHeight: true
                color: win.paneColor

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 14
                        Layout.rightMargin: 6
                        Layout.topMargin: 6
                        spacing: 4

                        Label {
                            objectName: "rootName"
                            Layout.fillWidth: true
                            text: backend.rootName
                            font.bold: true
                            elide: Text.ElideMiddle
                        }
                        ToolButton {
                            id: openButton
                            text: "⋯"
                            font.pixelSize: 18
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Open a folder or a file")
                            onClicked: openMenu.popup(openButton, 0, openButton.height)
                        }
                    }

                    ListView {
                        id: list
                        objectName: "tree"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: tree
                        currentIndex: tree.current
                        highlightMoveDuration: 0
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Item {
                            id: row
                            required property int index
                            required property string name
                            required property string path
                            required property int depth
                            required property bool isDir
                            required property bool expanded
                            width: ListView.view.width
                            height: 30

                            Rectangle {
                                anchors.fill: parent
                                anchors.leftMargin: 6
                                anchors.rightMargin: 6
                                radius: Math.min(4, theme.radius)
                                color: row.index === tree.current ? theme.colors.selection
                                       : rowMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                                       : "transparent"
                            }
                            Label {
                                id: disclosure
                                // Anchors, not x, so a right-to-left window mirrors it.
                                anchors.left: parent.left
                                anchors.leftMargin: 14 + row.depth * 16
                                anchors.verticalCenter: parent.verticalCenter
                                width: 14
                                font.pixelSize: 14
                                text: row.isDir ? (row.expanded ? "▾" : (win.rightToLeft ? "◂" : "▸")) : ""
                                color: win.muted
                            }
                            Label {
                                anchors.left: disclosure.right
                                anchors.leftMargin: 4
                                anchors.right: parent.right
                                anchors.rightMargin: 14
                                anchors.verticalCenter: parent.verticalCenter
                                text: row.name
                                // Mirroring flips this to the right in a right-to-left window.
                                horizontalAlignment: Text.AlignLeft
                                elide: Text.ElideRight
                                font.bold: row.isDir
                                color: !row.isDir && row.path === backend.currentFile ? theme.accent : theme.foreground
                            }
                            MouseArea {
                                id: rowMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                onClicked: mouse => {
                                    if (mouse.button === Qt.RightButton) {
                                        tree.current = row.index
                                        win.showMenu(row.path, row.isDir, row, mouse.x, mouse.y)
                                    } else {
                                        backend.activate(row.index)
                                    }
                                }
                            }
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.margins: 16
                        visible: tree.count === 0
                        text: qsTr("No Markdown files in this folder.")
                        color: win.muted
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }

            // Drag to resize the navigator.
            Rectangle {
                visible: win.showNavigator
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)

                MouseArea {
                    anchors.fill: parent
                    anchors.leftMargin: -3
                    anchors.rightMargin: -3
                    cursorShape: Qt.SplitHCursor
                    property real startX: 0
                    property int startWidth: 0
                    onPressed: mouse => {
                        startX = mapToGlobal(mouse.x, 0).x
                        startWidth = backend.navigatorWidth
                    }
                    onPositionChanged: mouse => {
                        const dx = mapToGlobal(mouse.x, 0).x - startX
                        backend.navigatorWidth = startWidth + (win.rightToLeft ? -dx : dx)
                    }
                }
            }

            // The document.
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0
                    visible: win.hasRoot || backend.currentFile !== ""

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 6
                        Layout.rightMargin: 6
                        Layout.topMargin: 6
                        spacing: 2

                        ToolButton {
                            text: win.rightToLeft ? "›" : "‹"
                            font.pixelSize: 20
                            enabled: backend.canGoBack
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Back")
                            onClicked: backend.back()
                        }
                        ToolButton {
                            text: win.rightToLeft ? "‹" : "›"
                            font.pixelSize: 20
                            enabled: backend.canGoForward
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Forward")
                            onClicked: backend.forward()
                        }
                        Label {
                            objectName: "relativePath"
                            Layout.fillWidth: true
                            Layout.leftMargin: 6
                            text: backend.relativePath
                            color: win.muted
                            elide: Text.ElideMiddle
                        }
                        ToolButton {
                            id: fileButton
                            text: "⋯"
                            font.pixelSize: 18
                            enabled: backend.currentFile !== ""
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Open this file in another app")
                            onClicked: win.showMenu(backend.currentFile, false, fileButton, 0, fileButton.height)
                        }
                    }

                    Flickable {
                        id: flick
                        objectName: "document"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        contentWidth: width
                        contentHeight: viewer.height + 96
                        boundsBehavior: Flickable.StopAtBounds
                        visible: backend.currentFile !== "" && backend.error === ""
                        ScrollBar.vertical: ScrollBar {}

                        TextEdit {
                            id: viewer
                            objectName: "viewer"
                            // A readable line length, centered in whatever is left.
                            width: Math.min(flick.width - 72, Math.round(860 * backend.zoom))
                            x: Math.round((flick.width - width) / 2)
                            y: 24
                            readOnly: true
                            selectByMouse: true
                            persistentSelection: true
                            textFormat: TextEdit.RichText
                            wrapMode: TextEdit.Wrap
                            color: theme.foreground
                            selectionColor: theme.colors.selection
                            selectedTextColor: theme.foreground
                            baseUrl: backend.baseUrl
                            onLinkActivated: link => backend.followLink(link)
                            onWidthChanged: backend.setReadingWidth(width)
                            Component.onCompleted: {
                                backend.setReadingWidth(width)
                                backend.attach(textDocument)
                            }

                            HoverHandler {
                                cursorShape: viewer.hoveredLink !== "" ? Qt.PointingHandCursor : Qt.IBeamCursor
                            }
                            TapHandler {
                                acceptedButtons: Qt.RightButton
                                onTapped: (point, button) => win.showMenu(backend.currentFile, false, viewer, point.position.x, point.position.y)
                            }
                        }
                    }

                    // Where the document would be, when there is none to show.
                    Label {
                        objectName: "placeholder"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.margins: 32
                        visible: !flick.visible
                        text: backend.error !== "" ? backend.error
                              : tree.count === 0 ? qsTr("Nothing to read here. Press O to open another folder.")
                              : qsTr("Pick a file on the left.")
                        color: backend.error !== "" ? theme.colors.red : win.muted
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                // A link's address while the pointer is on it.
                Label {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 8
                    visible: viewer.hoveredLink !== ""
                    text: viewer.hoveredLink
                    padding: 6
                    leftPadding: 10
                    rightPadding: 10
                    width: Math.min(implicitWidth, parent.width - 16)
                    elide: Text.ElideMiddle
                    font.pixelSize: 12
                    background: Rectangle {
                        color: win.paneColor
                        border.color: theme.colors.selection
                        radius: Math.min(4, theme.radius)
                    }
                }

                // Before any folder is open.
                ColumnLayout {
                    objectName: "welcome"
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 64, 420)
                    visible: !win.hasRoot && backend.currentFile === ""
                    spacing: 16

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Markdown Viewer")
                        font.pixelSize: 28
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Open a folder to read the Markdown files in it.")
                        color: win.muted
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Button {
                        id: welcomeButton
                        objectName: "openFolderButton"
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Open Folder")
                        highlighted: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.chooseFolder()
                        // A highlighted button colors its caption by Material's
                        // own rule, which can't read on every accent.
                        contentItem: Label {
                            text: welcomeButton.text
                            font: welcomeButton.font
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Press ? for the shortcuts")
                        color: win.muted
                        font.pixelSize: 12
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
            }
        }

        // A short message that goes away by itself.
        Label {
            objectName: "notice"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 24
            visible: backend.notice !== ""
            text: backend.notice
            width: Math.min(implicitWidth, parent.width - 48)
            wrapMode: Text.Wrap
            padding: 10
            leftPadding: 16
            rightPadding: 16
            background: Rectangle {
                color: win.paneColor
                border.color: theme.colors.selection
                radius: theme.radius
            }
            onTextChanged: if (text !== "") noticeTimer.restart()
            Timer {
                id: noticeTimer
                interval: 4000
                onTriggered: backend.clearNotice()
            }
        }
    }

    // What to do with a Markdown file.
    Menu {
        id: fileMenu
        objectName: "fileMenu"
        background: Rectangle {
            implicitWidth: 300
            implicitHeight: 40
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        property string path
        property var apps: []
        readonly property var preferred: apps.length > 0 && apps[0].isDefault ? apps[0] : null

        MenuItem {
            text: qsTr("Open Folder in File Manager")
            onTriggered: backend.showInFileManager(fileMenu.path)
        }
        MenuItem {
            text: fileMenu.preferred ? qsTr("Open in %1").arg(fileMenu.preferred.name) : qsTr("Open in Default App")
            onTriggered: backend.openWithDefault(fileMenu.path)
        }
        Menu {
            id: openWithMenu
            title: qsTr("Open With")
            background: Rectangle {
                implicitWidth: 300
                implicitHeight: 40
                color: theme.background
                border.color: theme.colors.selection
                radius: theme.radius
            }

            Instantiator {
                model: fileMenu.apps
                delegate: MenuItem {
                    required property var modelData
                    text: modelData.name
                    onTriggered: backend.openWith(modelData.id, fileMenu.path)
                }
                onObjectAdded: (index, object) => openWithMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => openWithMenu.removeItem(object)
            }
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Copy Path")
            onTriggered: backend.copyPath(fileMenu.path)
        }
    }

    // What to do with a folder in the navigator.
    Menu {
        id: folderMenu
        objectName: "folderMenu"
        background: Rectangle {
            implicitWidth: 300
            implicitHeight: 40
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        property string path

        MenuItem {
            text: qsTr("Open in File Manager")
            onTriggered: backend.showInFileManager(folderMenu.path)
        }
        MenuItem {
            text: qsTr("Show Only This Folder")
            onTriggered: backend.open(folderMenu.path)
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Copy Path")
            onTriggered: backend.copyPath(folderMenu.path)
        }
    }

    Menu {
        id: openMenu
        background: Rectangle {
            implicitWidth: 300
            implicitHeight: 40
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        MenuItem {
            text: qsTr("Open Folder…")
            onTriggered: backend.chooseFolder()
        }
        MenuItem {
            text: qsTr("Open File…")
            onTriggered: backend.chooseFile()
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 6
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "O", action: qsTr("Open a folder") },
                    { keys: "Shift+O", action: qsTr("Open a file") },
                    { keys: "↑ ↓", action: qsTr("Move through the files") },
                    { keys: "← →", action: qsTr("Close or open a folder") },
                    { keys: "Enter", action: qsTr("Open the selected file or folder") },
                    { keys: "B", action: qsTr("Show or hide the navigator") },
                    { keys: "Space", action: qsTr("Scroll down a page") },
                    { keys: "J K", action: qsTr("Scroll down or up") },
                    { keys: "G", action: qsTr("Go to the top") },
                    { keys: "Alt+← Alt+→", action: qsTr("Back or forward") },
                    { keys: "E", action: qsTr("Open the file in its default app") },
                    { keys: "F", action: qsTr("Open its folder in the file manager") },
                    { keys: "Menu", action: qsTr("More ways to open it") },
                    { keys: "Ctrl+= Ctrl+-", action: qsTr("Larger or smaller text") },
                    { keys: "R", action: qsTr("Reload") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 110
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
