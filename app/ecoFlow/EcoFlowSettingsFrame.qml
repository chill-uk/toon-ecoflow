// SPDX-License-Identifier: MIT
import QtQuick 2.1
import qb.base 1.0
import qb.components 1.0

Widget {
    id: root
    property EcoFlowApp app
    anchors.fill: parent
    onShown: content.prepare()

    EcoFlowSettings {
        id: content
        anchors.fill: parent
        anchors.margins: 12
        dim: screenStateController.dimmedColors
    }
}
