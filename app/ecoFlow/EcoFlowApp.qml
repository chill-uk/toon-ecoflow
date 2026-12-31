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
        // Toon 1's picker uses image://scaled + qtUtils.urlPath(), not a
        // normal QML Image. Use firmware resources for the picker; the
        // live metric cards still use our packaged transparent PNGs.
        // Picker labels have only 88 logical pixels and do not wrap.
        registerMetric("EcoFlowSocTile.qml", "Battery %", "qrc:/tsc/solarPanel_bars.png")
        registerMetric("EcoFlowEnergyTile.qml", "Stored", "qrc:/tsc/solarPanel_kwh.png")
        registerMetric("EcoFlowPowerTile.qml", "Battery W", "qrc:/apps/statusUsage/drawables/tile_elec_thumb.svg")
        registerMetric("EcoFlowSolarTile.qml", "Solar W", "qrc:/tsc/solarPanel_now.png")
        registerMetric("EcoFlowSolarTodayTile.qml", "Solar day", "qrc:/tsc/solarPanel_graph0.png")
    }
    function registerMetric(path, label, icon) {
        registry.registerWidget("tile", Qt.resolvedUrl(path), root, null,
                                {thumbLabel: label, thumbIcon: icon, thumbIconVAlignment: "center", thumbCategory: "general",
                                 thumbWeight: 30, baseTileWeight: 10})
    }
    FileIO {
        id: snapshot
        source: "file:///tmp/toon-ecoflow-live.json"
    }
    property var dailyHistory: []
    property real historyStart: 0
    function refresh() {
        try {
            var next = Telemetry.decode(snapshot.read(), Math.floor(Date.now()/1000))
            if (next.todayOk) {
                if (historyStart !== next.dayStart) { dailyHistory = []; historyStart = next.dayStart }
                dailyHistory = Telemetry.addPoint(dailyHistory, next)
                next.history = dailyHistory
            }
            telemetry = next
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
