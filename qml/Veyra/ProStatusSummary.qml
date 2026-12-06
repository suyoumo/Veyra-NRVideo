// Professional-view reusable presentation component.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick.Effects

ColumnLayout {
    id: summary
    spacing: 5
    // This block sits in the frame-rate card, whose natural height becomes
    // ProPage.metersHeight and from there the height of the native picture
    // window. 已开启 carries live readings ("… 当前约 60 fps", "已重排 43%"), so its
    // line count changes while a capture plays. The tallest count it has needed
    // at this width is reserved and never given back, so the native window is not
    // resized (region reset and swapchain resize included) about once a second -
    // that made the picture jump a line and flash (field report 2026-11-26).
    // A width change is a real re-layout and starts the reserve over.
    property int optionLines: 1
    readonly property real optionLineHeight: Math.ceil(optionsMetrics.height)
    FontMetrics { id: optionsMetrics; font.family: Theme.fontUi; font.pixelSize: 11 }
    Text {
        id: optionsText
        objectName: "run-active-options"
        Layout.fillWidth: true
        Layout.preferredHeight: summary.optionLines * summary.optionLineHeight + 1
        visible: veyra.runOptions.length > 0
        text: qsTr("已开启：%1").arg(veyra.runOptions.join("；"))
        color: Theme.t2
        font.family: Theme.fontUi
        font.pixelSize: 11
        wrapMode: Text.Wrap
        maximumLineCount: 3
        elide: Text.ElideRight
        onLineCountChanged: if (lineCount > summary.optionLines) summary.optionLines = lineCount
        onWidthChanged: summary.optionLines = 1
        HoverHandler { id: optionsHover }
        ToolTip.visible: optionsHover.hovered
        ToolTip.delay: 400
        ToolTip.text: text
    }
    ProStatusLight { Layout.fillWidth: true }
}
