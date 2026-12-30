// SPDX-License-Identifier: MIT
import QtQuick 2.1
import qb.base 1.0
import qb.components 1.0
import FileIO 1.0
import "Telemetry.js" as Telemetry

App {
    id: root
    property url overviewUrl: "EcoFlowOverview.qml"
    property url settingsFrameUrl: "EcoFlowSettingsFrame.qml"
    // Avoid a circular QML type dependency during app discovery.
    property var ecoFlowSettingsFrame: null
    property EcoFlowOverview ecoflowOverview
    property var telemetry: Telemetry.empty("Waiting for data")

    function init() {
        registry.registerWidget("screen", overviewUrl, root, "ecoflowOverview")
        registry.registerWidget("settingsFrame", settingsFrameUrl, root, "ecoFlowSettingsFrame",
                                {categoryName: "EcoFlow", categoryWeight: 320})
        registerMetric("EcoFlowSocTile.qml", "Battery charge")
        registerMetric("EcoFlowEnergyTile.qml", "Stored energy")
        registerMetric("EcoFlowPowerTile.qml", "Battery power")
        registerMetric("EcoFlowSolarTile.qml", "Solar power")
    }
    function registerMetric(path, label) {
        registry.registerWidget("tile", Qt.resolvedUrl(path), root, null,
                                {thumbLabel: label, thumbCategory: "general",
                                 thumbWeight: 30, baseTileWeight: 10})
    }
    FileIO {
        id: snapshot
        source: "file:///tmp/toon-ecoflow-live.json"
    }
    function refresh() {
        try {
            telemetry = Telemetry.decode(snapshot.read(), Math.floor(Date.now()/1000))
        } catch(e) { telemetry = Telemetry.empty("No data") }
    }
    Component.onCompleted: refresh()
    Timer {
        interval: 10000
        running: true
        repeat: true
        onTriggered: root.refresh()
    }
}
