// SPDX-License-Identifier: MIT
import QtQuick 2.1
import qb.components 1.0

Screen {
    id: root
    property bool dim: screenStateController.dimmedColors
    property var model: app.telemetry
    property bool settingsOpen: false
    onShown: { settingsOpen = false; app.refresh() }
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
        anchors.right: settingsButton.left
        anchors.verticalCenter: header.verticalCenter
        anchors.rightMargin: 12
        width: Math.max(0, Math.min(150, settingsButton.x - header.x - header.width - 24))
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideRight
        visible: !root.settingsOpen
        text: root.model.status + "  |  " + root.model.online
        color: root.model.status === "Live" ? "#33936d" : (root.dim ? "#ffcc7b" : "#996517")
        font.pixelSize: isNxt ? 17 : 14
    }
    Rectangle {
        id: settingsButton
        anchors.right: parent.right
        anchors.rightMargin: 24
        anchors.verticalCenter: header.verticalCenter
        width: 100; height: 34; radius: 5
        color: root.dim ? "#40554d" : "#c8dcd3"
        Text {
            anchors.centerIn: parent
            text: root.settingsOpen ? "Back" : "Settings"
            color: root.dim ? "#f0fbf4" : "#163a2e"
            font.bold: true; font.pixelSize: 15
        }
        MouseArea { anchors.fill: parent; onClicked: root.settingsOpen = !root.settingsOpen }
    }
    Grid {
        id: cards
        visible: !root.settingsOpen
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
        visible: !root.settingsOpen
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 8
        text: "Local read-only telemetry  |  " + root.model.age
        color: root.dim ? "#becfc5" : "#426358"
        font.pixelSize: isNxt ? 16 : 13
    }
    EcoFlowSettings {
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 12
        visible: root.settingsOpen
        dim: root.dim
    }
}
