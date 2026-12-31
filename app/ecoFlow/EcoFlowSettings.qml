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
    property bool editing: false
    property bool serviceReady: false
    property string messageKind: "neutral"
    property bool canSave: pending === "" && serviceReady &&
                           entry !== currentHost && Telemetry.validIPv4(entry)
    property string ink: dim ? "#edf5f1" : "#193c32"
    property string muted: dim ? "#a5bdb3" : "#536c62"
    property string surface: dim ? "#24332f" : "#f7faf8"
    property string outline: dim ? "#415a50" : "#c8d9d0"
    property string keyColor: dim ? "#34483e" : "#e4eee8"
    property string accent: dim ? "#36856b" : "#237b5c"
    property string warningColor: dim ? "#ffd499" : "#86551b"
    property int pad: root.height < 330 ? 10 : 14
    FileIO { id: settings; source: "file:///tmp/toon-ecoflow-settings.json" }
    FileIO { id: request; source: "file:///tmp/toon-ecoflow-host.request" }

    function refresh() {
        try {
            var d = JSON.parse(String(settings.read()))
            if (!d || (d.host !== "" && !Telemetry.validIPv4(d.host)) || typeof d.status !== "string") throw "invalid settings"
            serviceReady = true
            currentHost = d.host
            if (!editing && pending === "") entry = currentHost
            if (pending !== "" && d.requestedHost === pending && d.status !== "checking") {
                if (d.status === "saved" && d.host === pending) {
                    message = "Address saved"
                    messageKind = "success"
                    editing = false
                    entry = currentHost
                } else {
                    messageKind = "warning"
                    if (d.status === "different-group") message = "Different battery group. Address unchanged."
                    else if (d.status === "incomplete") message = "Not all batteries are online. Try again."
                    else message = currentHost ? "Could not verify address. Previous address retained." : "Could not verify address. Try again."
                }
                pending = ""
                deadline.stop()
            }
        } catch(e) { serviceReady = false; currentHost = "" }
    }
    function prepare() {
        refresh()
        if (pending === "") { editing = false; entry = currentHost; message = ""; messageKind = "neutral" }
    }
    onVisibleChanged: if (visible) prepare()
    Timer { interval: 3000; repeat: true; running: root.visible; onTriggered: root.refresh() }
    Timer {
        id: deadline; interval: 180000
        onTriggered: {
            if (root.pending !== "") {
                root.pending = ""
                root.message = "No response yet. Check service before retrying."
                root.messageKind = "warning"
            }
        }
    }
    function submit() {
        if (!canSave) return
        try {
            request.write(entry + "\n")
            if (String(request.read()).replace(/\s+$/,"") !== entry) throw "write failed"
            pending = entry
            message = "Checking address and battery group..."
            messageKind = "neutral"
            deadline.restart()
        } catch(e) { message = "Could not request address change"; messageKind = "warning" }
    }
    function edit(value) {
        if (pending !== "") return
        editing = true
        entry = value
        message = ""
        messageKind = "neutral"
    }

    Item {
        id: header
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 46
        Text {
            id: heading
            anchors.left: parent.left
            anchors.top: parent.top
            color: root.ink
            text: "Network connection"
            font.pixelSize: 22
            font.bold: true
        }
        Text {
            anchors.left: heading.left
            anchors.top: heading.bottom
            color: root.muted
            text: "STREAM master  |  Local Modbus TCP"
            font.pixelSize: 13
        }
        Row {
            anchors.right: parent.right
            anchors.verticalCenter: heading.verticalCenter
            spacing: 6
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 8; height: 8; radius: 4
                color: root.currentHost !== "" ? root.accent : root.warningColor
            }
            Text {
                color: root.muted
                text: root.currentHost !== "" ? "Configured" : root.serviceReady ? "Not configured" : "Unavailable"
                font.pixelSize: 13
            }
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width; height: 1
            color: root.outline
        }
    }

    Item {
        id: body
        anchors.top: header.bottom
        anchors.topMargin: 12
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom

        Rectangle {
            id: connection
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: Math.round((body.width - 12) * 0.54)
            radius: 9
            color: root.surface
            border.color: root.outline

            Item {
                id: form
                anchors.fill: parent
                anchors.margins: root.pad

                Text {
                    id: currentLabel
                    anchors.top: parent.top
                    anchors.left: parent.left
                    text: "CURRENT ADDRESS"
                    color: root.muted
                    font.pixelSize: 12
                    font.bold: true
                }
                Text {
                    id: currentValue
                    anchors.top: currentLabel.bottom
                    anchors.topMargin: 3
                    width: parent.width
                    text: root.currentHost || (root.serviceReady ? "Not configured" : "Service unavailable")
                    color: root.ink
                    font.pixelSize: 19
                    font.bold: true
                    elide: Text.ElideRight
                }
                Text {
                    id: addressLabel
                    anchors.top: currentValue.bottom
                    anchors.topMargin: root.height < 330 ? 11 : 17
                    text: "New master IP address"
                    color: root.muted
                    font.pixelSize: 14
                }
                Rectangle {
                    id: addressField
                    anchors.top: addressLabel.bottom
                    anchors.topMargin: 6
                    width: parent.width
                    height: root.height < 330 ? 39 : 46
                    radius: 6
                    color: root.dim ? "#17251f" : "#ffffff"
                    border.color: root.editing ? root.accent : root.outline
                    border.width: root.editing ? 2 : 1
                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        verticalAlignment: Text.AlignVCenter
                        text: root.entry || "IPv4 address"
                        color: root.entry ? root.ink : root.muted
                        font.pixelSize: Math.min(23, Math.floor(width / 9))
                        elide: Text.ElideRight
                    }
                }
                Rectangle {
                    id: saveButton
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: root.height < 330 ? 36 : 43
                    radius: 6
                    color: root.canSave ? (saveHit.pressed ? "#195940" : root.accent) : root.keyColor
                    Text {
                        anchors.centerIn: parent
                        text: root.pending !== "" ? "Verifying..." : "Save address"
                        color: root.canSave ? "#ffffff" : root.muted
                        font.pixelSize: 17
                        font.bold: true
                    }
                    MouseArea {
                        id: saveHit
                        anchors.fill: parent
                        enabled: root.canSave
                        onClicked: root.submit()
                    }
                }
                Text {
                    anchors.top: addressField.bottom
                    anchors.topMargin: 9
                    anchors.bottom: saveButton.top
                    anchors.bottomMargin: 8
                    width: parent.width
                    verticalAlignment: Text.AlignVCenter
                    text: root.message || (!root.serviceReady ? "Waiting for service settings." :
                          root.editing && root.entry !== "" && !Telemetry.validIPv4(root.entry) ? "Enter a valid IPv4 address." :
                          (root.currentHost === "" ? "Enter the STREAM master IP address to connect." : "Changes are verified against your existing battery group."))
                    color: root.messageKind === "warning" ? root.warningColor :
                           root.messageKind === "success" ? (root.dim ? "#a6e2c4" : root.accent) : root.muted
                    font.pixelSize: root.height < 330 ? 12 : 14
                    wrapMode: Text.WordWrap
                }
            }
        }

        Item {
            id: keypad
            anchors.left: connection.right
            anchors.leftMargin: 12
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom

            Item {
                id: keypadHeader
                width: parent.width
                height: 32
                Text {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: "IP keypad"
                    font.pixelSize: 15
                    font.bold: true
                    color: root.ink
                }
                Rectangle {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 60; height: 30; radius: 5
                    color: clearHit.pressed ? root.outline : root.keyColor
                    Text {
                        anchors.centerIn: parent
                        text: "Clear"
                        font.pixelSize: 13
                        color: root.muted
                    }
                    MouseArea {
                        id: clearHit
                        anchors.fill: parent
                        enabled: root.pending === ""
                        onClicked: root.edit("")
                    }
                }
            }
            Grid {
                id: keys
                anchors.top: keypadHeader.bottom
                anchors.topMargin: 6
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                columns: 3
                rows: 4
                spacing: 6
                Repeater {
                    model: ["1","2","3","4","5","6","7","8","9",".","0","Del"]
                    Rectangle {
                        width: (keys.width - 2*keys.spacing) / 3
                        height: (keys.height - 3*keys.spacing) / 4
                        radius: 6
                        color: keyHit.pressed ? root.outline : root.keyColor
                        border.color: root.outline
                        opacity: root.pending === "" ? 1 : 0.55
                        Text {
                            anchors.centerIn: parent
                            text: modelData
                            font.pixelSize: modelData === "Del" ? 15 : 23
                            font.bold: true
                            color: root.ink
                        }
                        MouseArea {
                            id: keyHit
                            anchors.fill: parent
                            enabled: root.pending === ""
                            onClicked: {
                                if (modelData === "Del") root.edit(root.entry.slice(0,-1))
                                else if (root.entry.length < 15) root.edit(root.entry + modelData)
                            }
                        }
                    }
                }
            }
        }
    }
}
