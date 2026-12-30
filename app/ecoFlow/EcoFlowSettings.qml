// SPDX-License-Identifier: MIT
import QtQuick 2.1
import FileIO 1.0
import "Telemetry.js" as Telemetry
Item {
    id: root
    property bool dim: false
    property string entry: ""
    property string currentHost: ""
    property string pending: ""
    property string message: ""
    property string ink: dim ? "#f0fbf4" : "#163a2e"
    property string buttonColor: dim ? "#40554d" : "#c8dcd3"
    FileIO { id: settings; source: "file:///tmp/toon-ecoflow-settings.json" }
    FileIO { id: request; source: "file:///tmp/toon-ecoflow-host.request" }

    function refresh() {
        try {
            var d = JSON.parse(String(settings.read()))
            if (!Telemetry.validIPv4(d.host)) throw "invalid settings"
            currentHost = d.host
            if (pending !== "" && d.requestedHost === pending && d.status !== "checking") {
                if (d.status === "saved" && d.host === pending) message = "Address saved"
                else if (d.status === "different-group") message = "Different EcoFlow group. Address unchanged."
                else if (d.status === "incomplete") message = "Not all batteries online. Try again."
                else message = "Could not verify address. Previous address retained."
                pending = ""
            }
        } catch(e) { currentHost = "" }
    }
    function prepare() {
        refresh()
        if (pending === "") { entry = currentHost; message = "" }
    }
    onVisibleChanged: if (visible) prepare()
    Timer { interval: 3000; repeat: true; running: root.visible; onTriggered: root.refresh() }
    Timer {
        id: deadline; interval: 180000
        onTriggered: {
            if (root.pending !== "") {
                root.pending = ""
                root.message = "No response yet. Check service status before retrying."
            }
        }
    }
    function submit() {
        if (pending !== "" || !Telemetry.validIPv4(entry) || currentHost === "") return
        try {
            request.write(entry + "\n")
            if (String(request.read()).replace(/\s+$/,"") !== entry) throw "write failed"
            pending = entry
            message = "Checking address and battery group..."
            deadline.restart()
        } catch(e) { message = "Could not request address change" }
    }
    Column {
        anchors.left: parent.left; anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: parent.width * 0.49
        spacing: Math.max(4, Math.min(12, root.height * 0.025))
        Text { text: "EcoFlow master IP address"; color: root.ink; font.pixelSize: Math.min(21, Math.max(15, root.height * 0.06)); font.bold: true; width: parent.width; wrapMode: Text.WordWrap }
        Text { text: "Current: " + (root.currentHost || "Service unavailable"); color: root.ink; font.pixelSize: Math.min(16, Math.max(12, root.height * 0.045)); width: parent.width; wrapMode: Text.WordWrap }
        Rectangle {
            width: parent.width; height: Math.min(48, root.height * 0.14); radius: 6
            color: root.buttonColor
            Text { anchors.centerIn: parent; text: root.entry || "IPv4 address"; color: root.ink; font.pixelSize: Math.min(25, root.width * 0.035) }
        }
        Text { text: root.message || "Enter the master's IPv4 address."; color: root.ink; width: parent.width; wrapMode: Text.WordWrap; font.pixelSize: Math.min(16, Math.max(12, root.height * 0.045)) }
        Rectangle {
            width: parent.width; height: Math.min(46, root.height * 0.14); radius: 6
            property bool enabledButton: root.pending === "" && root.currentHost !== "" && Telemetry.validIPv4(root.entry)
            color: enabledButton ? "#33936d" : root.buttonColor
            Text { anchors.centerIn: parent; text: "Save"; color: parent.enabledButton ? "white" : root.ink; font.pixelSize: 20; font.bold: true }
            MouseArea { anchors.fill: parent; enabled: parent.enabledButton; onClicked: root.submit() }
        }
        Rectangle {
            width: parent.width; height: Math.min(38, root.height * 0.12); radius: 6; color: root.buttonColor
            Text { anchors.centerIn: parent; text: "Clear"; color: root.ink; font.pixelSize: 17 }
            MouseArea { anchors.fill: parent; enabled: root.pending === ""; onClicked: root.entry = "" }
        }
    }
    Grid {
        id: keys
        anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom
        width: parent.width * 0.47
        columns: 3; rows: 4; spacing: 7
        Repeater {
            model: ["1","2","3","4","5","6","7","8","9",".","0","DEL"]
            Rectangle {
                width: (keys.width-2*keys.spacing)/3
                height: (keys.height-3*keys.spacing)/4
                radius: 6; color: root.buttonColor
                Text { anchors.centerIn: parent; text: modelData; color: root.ink; font.pixelSize: 23; font.bold: true }
                MouseArea {
                    anchors.fill: parent; enabled: root.pending === ""
                    onClicked: {
                        if (modelData === "DEL") root.entry = root.entry.slice(0,-1)
                        else if (root.entry.length < 15) root.entry += modelData
                    }
                }
            }
        }
    }
}
