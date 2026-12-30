// SPDX-License-Identifier: MIT
import QtQuick 2.1

Rectangle {
    id: card
    property string metric: "soc"
    property var model
    property bool dim: false
    property bool valid: !!model && (metric === "solar" ? model.solarOk : metric === "energy" ? model.energyOk : model.batteryOk)
    property string title: metric === "soc" ? "BATTERY CHARGE" :
                           metric === "energy" ? "STORED ENERGY" :
                           metric === "power" ? "BATTERY POWER" : "SOLAR POWER"
    property string value: !valid ? "--" : metric === "soc" ? model.soc :
                           metric === "energy" ? model.stored :
                           metric === "power" ? model.batteryPower : model.solar
    property string unit: metric === "soc" ? "%" : metric === "energy" ? "kWh" : "W"
    property string detail: !valid ? (model && metric === "energy" && model.batteryOk ? "Confirming capacity" : model ? model.status : "No data") :
                            metric === "energy" ? "of " + model.capacity + " kWh (est.)" :
                            metric === "power" ? "Signed power" :
                            metric === "soc" ? model.online + " batteries online" : model.age
    color: dim ? "#182625" : "#eef5f1"
    border.color: dim ? "#40615a" : "#b7d3c7"
    radius: 8

    Text {
        anchors.top: parent.top
        anchors.topMargin: Math.max(6, parent.height * 0.075)
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 12
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        text: card.title
        color: card.dim ? "#9cc6b6" : "#315c50"
        font.pixelSize: Math.min(20, Math.max(10, parent.height * 0.105))
        font.bold: true
    }
    Row {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: card.metric === "soc" ? -card.height * 0.05 : 0
        spacing: 4
        Text {
            id: valueText
            text: card.value
            color: card.dim ? "#f0fbf4" : "#163a2e"
            font.bold: true
            font.pixelSize: Math.min(48, Math.max(18, card.height * 0.29), card.width * 0.18)
        }
        Text {
            anchors.baseline: valueText.baseline
            text: card.unit
            color: card.dim ? "#9cc6b6" : "#315c50"
            font.pixelSize: Math.min(22, Math.max(11, card.height * 0.12))
        }
    }
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: footer.top
        anchors.margins: Math.max(7, parent.width * 0.07)
        height: Math.max(4, parent.height * 0.045)
        radius: height / 2
        visible: card.metric === "soc" && card.valid
        color: card.dim ? "#40554d" : "#c8dcd3"
        Rectangle {
            height: parent.height
            width: parent.width * (card.valid && card.model ? card.model.level : 0)
            radius: height / 2
            color: card.model && card.model.level < 0.3 ? "#d19a3b" : "#33936d"
        }
    }
    Text {
        id: footer
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.max(5, parent.height * 0.05)
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 12
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        text: card.detail
        color: card.dim ? "#c0cec7" : "#426358"
        font.pixelSize: Math.min(16, Math.max(10, parent.height * 0.09))
    }
}
