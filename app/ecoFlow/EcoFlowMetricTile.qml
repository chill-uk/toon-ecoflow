// SPDX-License-Identifier: MIT
import QtQuick 2.1
import qb.components 1.0

Tile {
    id: root
    property string metric: "soc"
    EcoFlowMetricCard {
        anchors.fill: parent
        anchors.margins: 4
        metric: root.metric
        model: app.telemetry
        dim: screenStateController.dimmedColors
    }
    // Let the native Tile handle short taps and long-press removal.
    onClicked: stage.openFullscreen(app.overviewUrl)
}
