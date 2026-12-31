// SPDX-License-Identifier: MIT
import QtQuick 2.1

Rectangle {
    id: card
    property string metric: "soc"
    property var model
    property bool dim: false
    property bool valid: !!model && (metric === "today" ? model.todayOk : metric === "solar" ? model.solarOk : metric === "energy" ? model.energyOk : model.batteryOk)
    property string title: metric === "soc" ? "Battery charge" :
                           metric === "energy" ? "Stored energy" :
                           metric === "power" ? "Battery power" :
                           metric === "today" ? "Solar today" : "Solar power"
    property string value: !valid ? "--" : metric === "soc" ? model.soc :
                           metric === "energy" ? model.stored :
                           metric === "power" ? model.batteryPower :
                           metric === "today" ? model.today : model.solar
    property string unit: metric === "soc" ? "%" : metric === "energy" || metric === "today" ? "kWh" : "W"
    property string detail: !valid ? (metric === "today" ? "Daily data unavailable" : model && metric === "energy" && model.batteryOk ? "Confirming capacity" : model ? model.status : "No data") :
                            metric === "energy" ? "of " + model.capacity + " kWh (est.)" :
                            metric === "power" ? "Signed power" :
                            metric === "soc" ? (model.energyOk ? model.stored + " / " + model.capacity + " kWh (est.)" : "Confirming capacity") :
                            metric === "today" ? (model.partial ? "Partial day • observed total" : "Cumulative today") : model.age
    property color ink: dim ? "#eeeeee" : "#404040"
    property color muted: dim ? "#bcbcbc" : "#666666"
    property color accent: metric === "solar" || metric === "today" ? "#d48b20" : "#268363"
    color: dim ? "#303030" : "#ffffff"
    radius: 5

    Text {
        anchors.top: parent.top
        anchors.topMargin: Math.max(5, parent.height * 0.065)
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 12
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        text: card.title
        color: card.ink
        font.pixelSize: Math.min(20, Math.max(11, parent.height * 0.115))
    }
    Image {
        visible: card.metric === "power" || card.metric === "solar" || card.metric === "energy"
        source: Qt.resolvedUrl(card.metric === "power" ? "thumb-power.png" : card.metric === "energy" ? "thumb-energy.png" : "thumb-solar.png")
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: parent.height * 0.22
        width: Math.min(45, parent.height * 0.27)
        height: width
        fillMode: Image.PreserveAspectFit
        smooth: true
    }
    Row {
        anchors.horizontalCenter: parent.horizontalCenter
        y: card.height * (card.metric === "soc" || card.metric === "today" ? 0.30 : 0.48)
        spacing: 4
        Text {
            id: valueText
            text: card.value
            color: card.ink
            font.bold: true
            font.pixelSize: Math.min(42, Math.max(18, card.height * 0.25), card.width * 0.17)
        }
        Text {
            anchors.baseline: valueText.baseline
            text: card.unit
            color: card.muted
            font.pixelSize: Math.min(19, Math.max(10, card.height * 0.12))
        }
    }
    Rectangle {
        visible: card.metric === "soc" && card.valid
        x: parent.width * 0.12
        y: parent.height * 0.65
        width: parent.width * 0.76
        height: Math.max(5, parent.height * 0.06)
        radius: height / 2
        color: card.dim ? "#555555" : "#e4e6e5"
        Rectangle {
            height: parent.height
            width: parent.width * (card.valid && card.model ? card.model.level : 0)
            radius: height / 2
            color: card.model && card.model.level < 0.3 ? "#d19a3b" : card.accent
        }
    }
    // Cumulative observed values only, no interpolated or fabricated hours.
    Item {
        visible: card.metric === "today" && card.valid
        x: parent.width * 0.10
        y: parent.height * 0.59
        width: parent.width * 0.80
        height: parent.height * 0.16
        Repeater {
            model: 25
            Rectangle {
                property var readings: card.model ? card.model.history : []
                property bool known: typeof readings[index] === "number"
                visible: known
                x: index * parent.width / 25
                width: Math.max(1, parent.width / 25 - 1)
                height: known ? Math.max(2, parent.height * Math.min(1, readings[index] / Math.max(1, card.model.todayWh))) : 0
                anchors.bottom: parent.bottom
                color: card.accent
            }
        }
    }
    Text {
        id: footer
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.max(5, parent.height * 0.06)
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 10
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        text: card.detail
        color: card.muted
        font.pixelSize: Math.min(15, Math.max(9, parent.height * 0.09))
    }
}
