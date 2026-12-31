// SPDX-License-Identifier: MIT
import QtQuick 2.1
import "qrc:/apps/homescreen/HomeApp.js" as HomeApp

// Optional, in-memory integration with the shared library in Toon 6.1.8.
// No firmware files are replaced. Keep the native resource fallback unless
// the corresponding local image is already loaded and the widget is ours.
Item {
    id: bridge
    visible: false
    property string categoryKey: "tscEcoFlow"

    function selectCategory() {
        var categories = HomeApp.tileCategories
        var general = categories && categories.general
        // A live native category proves that our import shares the picker
        // state. If the picker isn't initialized yet, use General safely.
        if (!general || !general.instance ||
            general.instance.type !== "general" ||
            typeof general.instance.addNewThumbnail !== "function" ||
            !general.instance.thumbnailContainerChildren ||
            general.instance.thumbnailContainerChildren.length === 0)
            return "general"
        // Never overwrite an existing category, even if its key matches.
        if (categories[categoryKey] !== undefined)
            return "general"
        categories[categoryKey] = {weight: 1290, instance: undefined, name: "EcoFlow"}
        return categoryKey
    }

    function readyIcon(key) {
        for (var i = 0; i < icons.count; ++i) {
            var image = icons.itemAt(i)
            if (image && image.iconKey === key && image.status === Image.Ready)
                return image.source
        }
        return null
    }

    function refreshIcons(category, widgets, owner) {
        var categories = HomeApp.tileCategories
        var entry = categories && categories[category]
        if (!entry || !entry.instance)
            return
        var children = entry.instance.thumbnailContainerChildren
        if (!children)
            return
        for (var i = 0; i < children.length; ++i) {
            var tile = children[i]
            var info = tile && tile.tileWidgetInfo
            if (!info || info.context !== owner || tile.iconSource === undefined)
                continue
            for (var j = 0; j < widgets.length; ++j) {
                if (widgets[j].uid !== undefined && info.uid === widgets[j].uid) {
                    var icon = readyIcon(widgets[j].key)
                    if (icon && String(tile.iconSource) !== String(icon))
                        tile.iconSource = icon
                    break
                }
            }
        }
    }

    // These small transparent images bypass the firmware's scaled provider.
    // Preload once so a damaged/missing PNG never replaces a working icon.
    Repeater {
        id: icons
        model: ["battery", "power", "solar", "today", "energy"]
        Image {
            property string iconKey: modelData
            source: Qt.resolvedUrl("picker-" + iconKey + ".png")
            asynchronous: false
            visible: false
        }
    }
}
