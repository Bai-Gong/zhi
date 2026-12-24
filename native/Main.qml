import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Baigong.Fang
import Baigong.Paper

Workspace {
    id: root
    readonly property bool reading: backend.current >= 0
    property bool showSide: true
    property bool showOutline: false
    property bool editing: false
    property bool allowExit: false
    property int closingTab: -1
    property string exportedName: ""
    function closeBook(i) {
        if (!backend.unsaved(i)) backend.close(i)
        else { closingTab=i; discard.open() }
    }
    onClosing: event => {
        if (backend.saving) {
            event.accepted = false
            root.report("正在导出，请等待完成或取消导出。")
        } else if (!allowExit && backend.dirty) {
            event.accepted=false
            closingTab=-1
            discard.open()
        }
    }
    Dialog {
        id: discard
        anchors.centerIn: parent; modal: true
        title: "放弃尚未导出的修改？"
        standardButtons: Dialog.Discard | Dialog.Cancel
        Label { text: "关闭后将丢失未导出的编辑。原文件会保留。" }
        onDiscarded: {
            if (root.closingTab < 0) { root.allowExit=true; root.close() }
            else backend.close(root.closingTab)
        }
    }
    function saveAs(mode) {
        output.mode = mode
        output.open()
    }
    FileDialog {
        id: output
        property string mode: "pdf"
        title: mode === "merge" ? "按标签顺序合并" : "保存副本"
        fileMode: FileDialog.SaveFile
        nameFilters: mode === "docx" ? ["Word 文档 (*.docx)"] : mode === "png" ? ["PNG 图片 (*.png)"] : ["PDF 文档 (*.pdf)"]
        defaultSuffix: mode === "docx" ? "docx" : mode === "png" ? "png" : "pdf"
        onAccepted: backend.output(selectedFile,mode,rangeField.text)
    }
    Dialog {
        id: conversion
        anchors.centerIn: parent
        modal: true
        width: 420
        title: "新文档转换设置"
        standardButtons: Dialog.Ok | Dialog.Cancel
        ColumnLayout {
            width: parent.width
            Label { text: "CSV 编码" }
            ComboBox { id: codec; model: ["UTF-8", "GB18030"] }
            Label { text: "Excel 工作表" }
            Field { id: sheets; Layout.fillWidth: true; placeholderText: "用英文逗号分隔，留空打开全部可见工作表" }
            CheckBox { id: hiddenSlides; text: "包含隐藏幻灯片" }
            Caption { text: "设置应用于下次打开的文件。已打开的文件需关闭后重开。" }
        }
        onOpened: {
            codec.currentIndex = backend.options.gb18030 ? 1 : 0
            sheets.text = backend.options.sheets || ""
            hiddenSlides.checked = backend.options.hidden || false
        }
        onAccepted: backend.options = {gb18030: codec.currentIndex === 1, sheets: sheets.text, hidden: hiddenSlides.checked}
    }
    FileDialog {
        id: imageFile
        title: "插入图片"
        nameFilters: ["图片 (*.png *.jpg *.jpeg)"]
        onAccepted: backend.addImage(selectedFile)
    }
    Dialog {
        id: extract
        anchors.centerIn: parent; modal: true; width: 380
        title: "提取页面"
        standardButtons: Dialog.Ok | Dialog.Cancel
        Field { id: rangeField; width: parent.width; placeholderText: "例如 1,3-5，留空提取当前页" }
        onAccepted: root.saveAs("extract")
    }
    Dialog {
        id: replace
        anchors.centerIn: parent; modal: true; width: 410
        title: "覆盖选中文字"
        standardButtons: Dialog.Ok | Dialog.Cancel
        ColumnLayout {
            width: parent.width
            Caption { text: "覆盖后原文仍可读取。请勿用于遮蔽敏感信息。" }
            TextArea {
                id: replacement
                Layout.fillWidth: true
                Layout.preferredHeight: 100
                wrapMode: TextEdit.Wrap
                clip: true
                background: Rectangle { color: Theme.raised; border.color: Theme.line }
            }
            RowLayout {
                Label { text: "字号" }
                SpinBox { id: sizeInput; from: 6; to: 144; value: 12; editable: true }
                CheckBox { id: bold; text: "粗体" }
                ComboBox { id: ink; model: ["黑色","蓝色","红色"] }
            }
            Caption { text: "超出选区的文字将被裁切。" }
        }
        onOpened: { replacement.text = backend.selected; replacement.forceActiveFocus() }
        onAccepted: backend.replaceText(replacement.text,sizeInput.value,["#202020","#194cb5","#ac3029"][ink.currentIndex],bold.checked)
    }
    property bool searching: false
    title: (reading ? backend.tabs[backend.current] + "  —  " : "") + "百工·纸"
    openFilters: ["支持的文档 (*.pdf *.docx *.xlsx *.pptx *.csv *.png *.jpg *.jpeg)", "PDF 文档 (*.pdf)", "Office 文档 (*.docx *.xlsx *.pptx *.csv)", "图片 (*.png *.jpg *.jpeg)"]
    multiple: FileDialog.OpenFiles
    onFilesChosen: files => { for (let url of files) backend.open(url) }
    Timer { id: notice; interval: 4000; onTriggered: root.exportedName="" }
    statusText: exportedName || (backend.loading ? "正在打开文档…" : reading ? backend.tabs[backend.current] : "本地阅读")
    detailText: backend.converted ? "本地转换预览 · 复杂版式可能简化" : reading ? "第 " + (backend.page + 1) + " / " + backend.pages + " 页    " + Math.round(backend.scale * 100) + "%" : "PDF · Office · 图片"
    Connections {
        target: backend
        function onExported(path) { root.exportedName = "已导出  " + decodeURIComponent(path.toString().split("/").pop()); notice.restart() }
        function onFailed(message) { root.report(message) }
        function onCurrentChanged() {
            query.clear()
            root.searching = false
            if (root.reading) paper.forceActiveFocus()
        }
        function onPositionChanged() {
            if (!pageField.activeFocus) pageField.text = String(backend.page + 1)
            if (!zoomField.activeFocus) zoomField.text = Math.round(backend.scale * 100) + "%"
            if (root.showSide) thumbs.positionViewAtIndex(backend.page, ListView.Contain)
        }
    }
    Action { id: openFile; text: "打开文档…"; shortcut: StandardKey.Open; onTriggered: root.chooseFiles() }
    Action { id: closeTab; text: "关闭标签"; shortcut: StandardKey.Close; enabled: root.reading; onTriggered: root.closeBook(backend.current) }
    Action { id: prev; text: "上一页"; shortcut: "PgUp"; enabled: backend.page > 0; onTriggered: backend.jump(backend.page - 1) }
    Action { id: next; text: "下一页"; shortcut: "PgDown"; enabled: backend.page + 1 < backend.pages; onTriggered: backend.jump(backend.page + 1) }
    Action { id: zoomIn; text: "放大"; shortcut: StandardKey.ZoomIn; enabled: root.reading; onTriggered: backend.zoom(backend.scale * 1.1) }
    Action { id: zoomOut; text: "缩小"; shortcut: StandardKey.ZoomOut; enabled: root.reading; onTriggered: backend.zoom(backend.scale / 1.1) }
    Action {
        id: search
        text: "查找"
        shortcut: StandardKey.Find
        enabled: root.reading
        onTriggered: {
            root.searching = true
            query.forceActiveFocus()
            query.selectAll()
        }
    }
    menuBar: MenuBar {
        Menu {
            title: "文件"
            MenuItem { action: openFile }
            MenuItem { text: "转换设置…"; onTriggered: conversion.open() }
            MenuItem { text: "原文提取为 Word…"; enabled: root.reading && !backend.saving; onTriggered: root.saveAs("docx") }
            MenuItem { action: Action { text: "另存 PDF 副本…"; shortcut: StandardKey.SaveAs; enabled: root.reading && !backend.saving; onTriggered: root.saveAs("pdf") } }
            MenuItem { text: "提取页面…"; enabled: root.reading && !backend.saving; onTriggered: extract.open() }
            MenuItem { text: "合并所有标签…"; enabled: backend.tabs.length > 1 && !backend.saving; onTriggered: root.saveAs("merge") }
            MenuItem { text: "当前页导出 PNG…"; enabled: root.reading && !backend.saving; onTriggered: root.saveAs("png") }
            MenuSeparator {}
            MenuItem { action: closeTab }
            MenuItem { text: "关闭窗口"; onTriggered: root.close() }
        }
        Menu {
            title: "编辑"
            MenuItem { action: Action { text: "撤销"; shortcut: StandardKey.Undo; enabled: backend.canUndo; onTriggered: backend.edit("undo") } }
            MenuItem { action: Action { text: "重做"; shortcut: StandardKey.Redo; enabled: backend.canRedo; onTriggered: backend.edit("redo") } }
            MenuSeparator {}
            MenuItem { action: Action { text: "复制"; shortcut: StandardKey.Copy; enabled: paper.activeFocus && backend.selected.length > 0; onTriggered: backend.copy() } }
            MenuItem { action: Action { text: "全选当前页"; shortcut: StandardKey.SelectAll; enabled: paper.activeFocus; onTriggered: backend.selectAll() } }
            MenuItem { action: search }
        }
        Menu {
            title: "显示"
            MenuItem { action: prev }
            MenuItem { action: next }
            MenuSeparator {}
            MenuItem { action: zoomIn }
            MenuItem { action: zoomOut }
            MenuItem { action: Action { text: "实际尺寸"; shortcut: "Ctrl+0"; onTriggered: backend.zoom(1) } }
            MenuItem { text: "适合宽度"; onTriggered: paper.fit(false) }
            MenuItem { text: "适合页面"; onTriggered: paper.fit(true) }
        }
    }
    header: Column {
        visible: root.reading
        height: visible ? implicitHeight : 0
        Strip {
            width: parent.width
            implicitHeight: 44
            Command { text: "打开"; onClicked: openFile.trigger() }
            ListView {
                id: tabs
                orientation: ListView.Horizontal
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 4
                model: backend.tabs
                currentIndex: backend.current
                delegate: Rectangle {
                    required property int index
                    required property string modelData
                    height: 34; y: 5
                    width: Math.min(232, tabName.implicitWidth + 54)
                    radius: 6
                    color: index === backend.current ? Theme.soft : tabHover.hovered ? Theme.canvas : "transparent"
                    HoverHandler { id: tabHover }
                    TapHandler { onTapped: backend.activate(index) }
                    Label {
                        id: tabName
                        textFormat: Text.PlainText
                        anchors.verticalCenter: parent.verticalCenter
                        x: 12
                        width: parent.width - 48
                        text: modelData
                        elide: Text.ElideMiddle
                        color: index === backend.current ? Theme.accent : Theme.ink
                    }
                    Command {
                        anchors.right: parent.right
                        text: "×"; hint: "关闭此文档"
                        onClicked: root.closeBook(index)
                    }
                }
            }
        }
        Strip {
            width: parent.width
            Command { text: "侧栏"; checked: root.showSide; onClicked: root.showSide = !root.showSide }
            ToolSeparator {}
            Command { text: "‹"; hint: "上一页"; enabled: prev.enabled; onClicked: prev.trigger() }
            Field {
                id: pageField
                Layout.preferredWidth: 56
                horizontalAlignment: Text.AlignHCenter
                Accessible.name: "跳至页码"
                text: "1"
                validator: IntValidator { bottom: 1; top: Math.max(1,backend.pages) }
                onAccepted: {
                    backend.jump(Number(text) - 1)
                    paper.forceActiveFocus()
                }
                onActiveFocusChanged: if (!activeFocus) text = String(backend.page + 1)
            }
            Caption { text: "/  " + backend.pages }
            Command { text: "›"; hint: "下一页"; enabled: next.enabled; onClicked: next.trigger() }
            ToolSeparator {}
            Command { text: "−"; hint: "缩小"; onClicked: zoomOut.trigger() }
            Field {
                id: zoomField
                Layout.preferredWidth: 66
                horizontalAlignment: Text.AlignHCenter
                Accessible.name: "缩放百分比"
                text: "100%"
                onAccepted: {
                    const value = Number(text.trim().replace(/%$/, ""))
                    if (value > 0) backend.zoom(value / 100)
                    paper.forceActiveFocus()
                }
                onActiveFocusChanged: if (!activeFocus) text = Math.round(backend.scale * 100) + "%"
            }
            Command { text: "+"; hint: "放大"; onClicked: zoomIn.trigger() }
            Command { text: "适宽"; onClicked: paper.fit(false) }
            Command { text: "整页"; onClicked: paper.fit(true) }
            Item { Layout.fillWidth: true }
            Command { visible: backend.converted; text: "导出 PDF"; primary: true; enabled: !backend.saving; onClicked: root.saveAs("pdf") }
            Command { text: "编辑"; checked: root.editing; onClicked: root.editing = !root.editing }
            Command { text: "查找"; checked: root.searching; onClicked: search.trigger() }
            Command { text: "复制"; enabled: backend.selected.length > 0; onClicked: backend.copy() }
        }
        Strip {
            width: parent.width
            visible: root.editing
            spacing: 1
            Command { text: "撤销"; enabled: backend.canUndo; onClicked: backend.edit("undo") }
            Command { text: "重做"; enabled: backend.canRedo; onClicked: backend.edit("redo") }
            ToolSeparator {}
            Command { text: "前移"; enabled: backend.page > 0; onClicked: backend.edit("earlier") }
            Command { text: "后移"; enabled: backend.page+1 < backend.pages; onClicked: backend.edit("later") }
            Command { text: "旋转"; hint: "顺时针旋转当前页"; onClicked: backend.edit("right") }
            Command { text: "删除页"; destructive: true; enabled: backend.pages > 1; onClicked: backend.edit("delete") }
            ToolSeparator {}
            Command { text: "高亮"; enabled: backend.selected.length > 0; onClicked: backend.edit("highlight") }
            Command { text: "覆盖文字"; enabled: backend.selected.length > 0; onClicked: replace.open() }
            Command { text: "插图"; hint: "插入选区，没有选区时在页面居中"; onClicked: imageFile.open() }
            Item { Layout.fillWidth: true }
            Command { text: "提取"; enabled: !backend.saving; onClicked: extract.open() }
            Command { text: backend.saving ? "取消导出" : "另存副本"; primary: true; onClicked: backend.saving ? backend.cancelOutput() : root.saveAs("pdf") }
        }
        Strip {
            width: parent.width
            visible: root.searching
            Field {
                id: query
                Layout.fillWidth: true
                placeholderText: "在当前文档中查找"
                onTextChanged: debounce.restart()
                onAccepted: backend.nextMatch(1)
                Keys.onEscapePressed: dismiss.clicked()
                Timer { id: debounce; interval: 200; onTriggered: backend.findText(query.text) }
            }
            Caption { text: backend.hits ? (backend.hit+1) + " / " + backend.hits : "0 处匹配" }
            Command { text: "上一个"; onClicked: backend.nextMatch(-1) }
            Command { text: "下一个"; onClicked: backend.nextMatch(1) }
            Command { id: dismiss; text: "关闭"; onClicked: { root.searching=false; query.clear(); paper.forceActiveFocus() } }
        }
    }
    RowLayout {
        anchors.fill: parent
        visible: root.reading
        spacing: 0
        Panel {
            Layout.preferredWidth: 202
            Layout.fillHeight: true
            visible: root.showSide
            Row {
                id: sideTabs
                anchors.horizontalCenter: parent.horizontalCenter
                y: 10
                spacing: 6
                Command { text: "缩略图"; checked: !root.showOutline; onClicked: root.showOutline=false }
                Command { text: "目录"; checked: root.showOutline; onClicked: root.showOutline=true }
            }
            ListView {
                id: thumbs
                anchors.fill: parent
                anchors.topMargin: 54
                visible: !root.showOutline
                model: visible ? backend.pages : 0
                clip: true
                spacing: 8
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    required property int index
                    width: thumbs.width - 16
                    x: 8
                    height: 166
                    onClicked: backend.jump(index)
                    background: Rectangle {
                        color: index === backend.page ? Theme.soft : Theme.canvas
                        border.color: index === backend.page ? Theme.accent : "transparent"
                        radius: 7
                    }
                    PaperView {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 9
                        width: 132; height: 128
                        shelf: backend
                        thumbnail: index
                    }
                    Caption {
                        text: index+1
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom; anchors.bottomMargin: 6
                    }
                }
            }
            ListView {
                anchors.fill: parent
                anchors.topMargin: 54
                clip: true
                visible: root.showOutline
                model: backend.outline
                ScrollBar.vertical: ScrollBar {}
                Caption { visible: parent.count === 0; anchors.horizontalCenter: parent.horizontalCenter; text: "此文档没有目录" }
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    leftPadding: 14 + Math.min(6, modelData.level)*12
                    contentItem: Label { text: modelData.title; textFormat: Text.PlainText; elide: Text.ElideRight }
                    onClicked: backend.jump(modelData.page)
                }
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            PaperView { id: paper; anchors.fill: parent; shelf: backend; focus: true }
            ScrollBar {
                anchors.right: parent.right; height: parent.height
                orientation: Qt.Vertical
                size: paper.proportion
                position: paper.vertical
                active: hovered || pressed
                policy: ScrollBar.AlwaysOn
                onPositionChanged: if (pressed) paper.scrollTo(paper.horizontal,position)
            }
            ScrollBar {
                anchors.bottom: parent.bottom; width: parent.width
                orientation: Qt.Horizontal
                size: paper.fraction
                position: paper.horizontal
                active: hovered || pressed
                visible: size < 1
                onPositionChanged: if (pressed) paper.scrollTo(position,paper.vertical)
            }
        }
    }
    RowLayout {
        anchors.centerIn: parent
        width: Math.min(960, parent.width - 120)
        height: Math.min(460, parent.height - 80)
        visible: !root.reading
        spacing: 64
        ColumnLayout {
            Layout.preferredWidth: 296
            spacing: 18
            Item {
                Layout.preferredWidth: 92; Layout.preferredHeight: 100
                Rectangle { x: 7; y: 8; width: 62; height: 80; rotation: -13; radius: 5; color: Theme.soft; border.color: Theme.accent }
                Rectangle {
                    x: 20; y: 8; width: 62; height: 80; rotation: 6; radius: 5; color: Theme.accent
                    Label { anchors.centerIn: parent; text: "纸"; color: Theme.accentText; font.pixelSize: 32; font.family: "Songti SC" }
                }
            }
            Label { text: "百工·纸"; font.pixelSize: 36; font.weight: Font.DemiBold }
            Caption { text: "拖入 PDF、Office 文档或图片"; font.pixelSize: 14 }
            Item { Layout.preferredHeight: 4 }
            Command { text: "打开文档"; primary: true; implicitHeight: 40; Layout.preferredWidth: 164; onClicked: root.chooseFiles() }
            Command { text: "转换设置"; onClicked: conversion.open() }
            Command { visible: backend.restoreCount > 0; text: "恢复上次会话（" + backend.restoreCount + "）"; onClicked: backend.restore() }
        }
        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 12
            RowLayout {
                Label { text: "最近打开"; font.pixelSize: 17; font.weight: Font.DemiBold; Layout.fillWidth: true }
                Command { text: "清空记录"; visible: history.count > 0; onClicked: backend.clearRecent() }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
            ListView {
                id: history
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true
                model: backend.recent
                ScrollBar.vertical: ScrollBar {}
                Caption { visible: history.count === 0; text: "打开的文档会显示在这里"; y: 12; font.pixelSize: 14 }
                delegate: ItemDelegate {
                    required property var modelData
                    width: history.width; height: 61
                    onClicked: backend.open(modelData.url)
                    contentItem: Column {
                        spacing: 5
                        Label { text: modelData.title; textFormat: Text.PlainText; width: parent.width; elide: Text.ElideMiddle }
                        Caption { text: modelData.path; width: parent.width; elide: Text.ElideMiddle }
                    }
                }
            }
        }
    }
    Column {
        anchors.centerIn: parent
        visible: backend.loading
        BusyIndicator { anchors.horizontalCenter: parent.horizontalCenter; running: backend.loading }
        Command { text: "取消加载"; onClicked: backend.cancelLoad() }
    }
}
