// Professional-view reusable presentation component.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick.Effects

RowLayout {
    id: light
    spacing: 8
    readonly property string action: veyra.runStatusAction
    readonly property string summary: veyra.runStatus + (action.length > 0 ? " · " + action : "")
    readonly property string description: summary + (veyra.runStatusDetail.length > 0 ? " · " + veyra.runStatusDetail : "")
    readonly property color tone: veyra.runStatusLevel === "ok" ? Theme.ok
                                : veyra.runStatusLevel === "warn" ? Theme.warn
                                : veyra.runStatusLevel === "err" ? Theme.err : Theme.tint(0.3)
    Item {
        Layout.fillWidth: true
        Layout.minimumWidth: 32
        Layout.preferredHeight: 4
        Rectangle {
            id: strip
            anchors.fill: parent
            radius: 2
            color: light.tone
            opacity: veyra.runStatusLevel === "idle" ? 0.35 : 0.9
            Behavior on color { enabled: strip.visible; ColorAnimation { duration: Theme.d(300) } }
        }
        // Skip MultiEffect glow in software UI mode to save CPU overhead.
        Loader {
            anchors.fill: strip
            active: veyra.runStatusLevel !== "idle" && !(typeof vySoftwareUi !== "undefined" && vySoftwareUi)
            sourceComponent: MultiEffect {
                source: strip
                opacity: strip.opacity
                shadowEnabled: true; shadowColor: light.tone; shadowBlur: 0.6; shadowVerticalOffset: 0; blurMax: 12; autoPaddingEnabled: true
            }
        }
    }
    ColumnLayout {
        spacing: 2
        Layout.maximumWidth: Math.max(0, light.width - 40)
        Layout.preferredWidth: Math.min(implicitWidth, light.width * 0.85)
        // The block below is always two lines tall: while this text carries the
        // whole description it reserves the tallest line count it has needed at
        // this width (never given back), and with light.action set it takes one
        // line and the detail below takes the second. It has to be constant:
        // this block's height becomes ProPage.metersHeight and from there the
        // height of the native picture window, and runStatusDetail is a live
        // reading whose 1<->2 line flips resized (and, with the region reset,
        // flashed) the picture about once a second (field report 2026-11-26).
        FontMetrics { id: statusMetrics; font.family: Theme.fontUi; font.pixelSize: 11 }
        Text {
            id: statusText
            objectName: "run-status"
            property int reservedLines: 1
            readonly property int rowLines: light.action.length > 0 ? 1 : Math.max(1, reservedLines)
            Layout.fillWidth: true
            Layout.preferredHeight: Math.ceil(rowLines * statusMetrics.height) + 1
            text: (light.action.length > 0 ? light.summary : light.description).replace(/ fps\b/g, "\u00A0fps")
            color: light.tone
            font.family: Theme.fontUi
            font.pixelSize: 11
            font.weight: Font.Medium
            horizontalAlignment: Text.AlignRight
            wrapMode: Text.Wrap
            maximumLineCount: light.action.length > 0 ? 1 : 2
            elide: Text.ElideRight
            onLineCountChanged: if (light.action.length === 0 && lineCount > reservedLines) reservedLines = lineCount
            onWidthChanged: reservedLines = 1
            Accessible.name: text
            Accessible.description: veyra.runStatusHint
        }
        Text {
            Layout.fillWidth: true
            visible: light.action.length > 0 && text.length > 0
            text: veyra.runStatusDetail
            color: light.tone
            font.family: Theme.fontUi
            font.pixelSize: 11
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideRight
        }
        VButton {
            objectName: "fg-one-click-downgrade"
            Layout.alignment: Qt.AlignRight
            visible: (veyra.fgDowngradeLabel || "").length > 0
            primary: true
            text: veyra.fgDowngradeLabel || ""
            onClicked: veyra.applyFgDowngrade()
        }
        HoverHandler { id: statusHover }
        ToolTip {
            id: statusTip
            objectName: "run-status-tooltip"
            visible: statusHover.hovered && text.length > 0
            delay: 400
            width: Math.min(360, Math.max(0, light.Window.width - 24))
            text: light.description + (veyra.runStatusHint.length > 0 ? "\n\n" + veyra.runStatusHint : "")
            contentItem: Text {
                text: statusTip.text
                color: Theme.t1
                font.family: Theme.fontUi
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
        }
    }
}
