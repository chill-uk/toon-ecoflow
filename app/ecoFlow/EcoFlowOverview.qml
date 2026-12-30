// SPDX-License-Identifier: MIT
import QtQuick 2.1
import qb.components 1.0

Screen {
    id: root
    property bool dim: screenStateController.dimmedColors
    property var model: app.telemetry
    onShown: app.refresh()
    Text {
        id: header
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: 12
        color: root.dim ? "#f0fbf4" : "#163a2e"
        text: "EcoFlow STREAM"
        font.bold: true
        font.pixelSize: isNxt ? 28 : 23
    }
    Text {
        id: status
        anchors.right: parent.right
        anchors.verticalCenter: header.verticalCenter
        anchors.rightMargin: 24
        width: Math.max(0, Math.min(150, root.width - header.x - header.width - 48))
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideRight
        text: root.model.status + "  |  " + root.model.online
        color: root.model.status === "Live" ? "#33936d" : (root.dim ? "#ffcc7b" : "#996517")
        font.pixelSize: isNxt ? 17 : 14
    }
    Grid {
        id: cards
        anchors.top: header.bottom
        anchors.bottom: note.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 12
        columns: 2
        rows: 2
        spacing: 9
        Repeater {
            model: ["soc", "energy", "power", "solar"]
            EcoFlowMetricCard {
                width: (cards.width - cards.spacing) / 2
                height: (cards.height - cards.spacing) / 2
                metric: modelData
                model: root.model
                dim: root.dim
            }
        }
    }
    Text {
        id: note
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 8
        text: "Local read-only telemetry  |  " + root.model.age
        color: root.dim ? "#becfc5" : "#426358"
        font.pixelSize: isNxt ? 16 : 13
    }
}
