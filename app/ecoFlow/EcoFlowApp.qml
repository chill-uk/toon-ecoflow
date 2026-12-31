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

    property var pickerBridge: null
    property string pickerCategory: "general"
    property var pickerWidgets: []

    function init() {
        registry.registerWidget("screen", overviewUrl, root, "ecoflowOverview")
        registry.registerWidget("settingsFrame", settingsFrameUrl, root, "ecoFlowSettingsFrame",
                                {categoryName: "EcoFlow", categoryWeight: 320})
        // Optional firmware integration: load separately so an unavailable
        // internal resource cannot prevent the app from being discovered.
        try {
            var component = Qt.createComponent("EcoFlowPicker.qml")
            if (component.status === Component.Ready) {
                pickerBridge = component.createObject(root)
                if (pickerBridge)
                    pickerCategory = pickerBridge.selectCategory()
            }
        } catch (e) {
            console.log("EcoFlow picker extension unavailable:", e)
            pickerCategory = "general"
        }
        // Keep the five original URLs. The four current tiles come first,
        // with the redundant legacy stored-energy tile last.
        registerMetric("EcoFlowSocTile.qml", "Battery %", "qrc:/tsc/solarPanel_bars.png", "battery", 310)
        registerMetric("EcoFlowPowerTile.qml", "Battery W", "qrc:/apps/statusUsage/drawables/tile_elec_thumb.svg", "power", 320)
        registerMetric("EcoFlowSolarTile.qml", "Solar W", "qrc:/tsc/solarPanel_now.png", "solar", 330)
        registerMetric("EcoFlowSolarTodayTile.qml", "Solar day", "qrc:/tsc/solarPanel_graph0.png", "today", 340)
        registerMetric("EcoFlowEnergyTile.qml", "Stored", "qrc:/tsc/solarPanel_kwh.png", "energy", 350)
        refreshPicker()
    }
    function registerMetric(path, label, icon, key, weight) {
        var uid = registry.registerWidget("tile", Qt.resolvedUrl(path), root, null,
                                {thumbLabel: label, thumbIcon: icon, thumbIconVAlignment: "center", thumbCategory: pickerCategory,
                                 thumbWeight: weight, baseTileWeight: 10})
        pickerWidgets.push({uid: uid, key: key})
    }
    function refreshPicker() {
        if (pickerBridge) {
            try {
                pickerBridge.refreshIcons(pickerCategory, pickerWidgets, root)
            } catch (e) {
                console.log("EcoFlow picker icons unavailable:", e)
            }
        }
    }
    FileIO {
        id: snapshot
        source: "file:///tmp/toon-ecoflow-live.json"
    }
    property var dailyHistory: []
    property real historyStart: 0
    function refresh() {
        refreshPicker()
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
