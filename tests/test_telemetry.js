// SPDX-License-Identifier: MIT
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const context = {};
vm.createContext(context);
vm.runInContext(fs.readFileSync("app/ecoFlow/Telemetry.js", "utf8"), context);
const now = 1798623813;
const d = {schemaVersion: 1, sampledAt: now-20, result:"ok", status:"unchanged",
    groupId: 1439240194, deviceCount:5, onlineCount:5, pvPowerW:0,
    battery: {status:"ok",sampledAt:now-10,powerW:8,socPercent:25,
        fullCapacityWh:16528,estimatedStoredWh:4132}};
const decode = x => context.decode(JSON.stringify(x),now);
let m = decode(d);
assert.equal(m.status,"Live");assert.equal(m.solar,"0");assert.equal(m.soc,"25");
assert.equal(m.stored,"4.13");assert.equal(m.capacity,"16.53");assert.equal(m.batteryPower,"+8");
assert.equal(m.level,0.25);assert.equal(m.online,"5/5");
m=decode({...d,sampledAt:now-181});
assert.equal(m.status,"Data stale");assert.equal(m.solar,"--");assert.equal(m.soc,"--");
assert.equal(decode({...d,sampledAt:now+60}).status,"Data stale");
m=decode({...d,battery:{...d.battery,status:"read-failed"}});
assert.equal(m.status,"Battery unavailable");assert.equal(m.solar,"0");assert.equal(m.soc,"--");
m=decode({...d,battery:{...d.battery,sampledAt:now-181}});
assert.equal(m.batteryOk,false);assert.equal(m.solarOk,true);
m=decode({...d,onlineCount:4});
assert.equal(m.status,"Incomplete group");assert.equal(m.solarOk,false);assert.equal(m.batteryOk,false);
m=decode({...d,status:"topology-changed"});
assert.equal(m.status,"Incomplete group");assert.equal(m.batteryOk,false);
m=decode({...d,battery:{...d.battery,socPercent:0,powerW:-400,estimatedStoredWh:0}});
assert.equal(m.soc,"0");assert.equal(m.batteryPower,"-400");assert.equal(m.stored,"0.00");
assert.equal(decode({...d,battery:{...d.battery,socPercent:101}}).batteryOk,false);
assert.equal(decode({...d,result:"error"}).status,"Read failed");
assert.equal(context.decode("partial json", now).status,"No data");
assert.equal(decode({...d,schemaVersion:2}).status,"No data");
m=decode({...d,battery:{...d.battery,fullCapacityWh:null,estimatedStoredWh:null}});
assert.equal(m.batteryOk,true);assert.equal(m.energyOk,false);assert.equal(m.soc,"25");
assert.equal(m.stored,"--");
assert.equal(context.validIPv4("192.168.1.128"),true);
for(const ip of ["192.168.1.256","192.168.01.128","1.2.3","1.2.3.4;echo","1.2.3.4\n",""])assert.equal(context.validIPv4(ip),false);
// Signed measurements remain neutral: no unverified direction semantics.
assert.equal(decode({...d,battery:{...d.battery,powerW:0.1}}).batteryPower,"0");
assert.equal(decode({...d,battery:{...d.battery,powerW:-0.1}}).batteryPower,"0");
const today = {...d,adjustedSolarWh:1234,daily:{start:now-3600,end:now+82800,wh:234,partial:true}};
m=decode(today);
assert.equal(m.todayOk,true);assert.equal(m.today,"0.23");assert.equal(m.partial,true);
assert.equal(context.addPoint([],m)[0],234);
assert.equal(decode(d).todayOk,false);
assert.equal(decode({...today,status:"reset-pending"}).todayOk,false);
assert.equal(decode({...today,daily:{...today.daily,wh:1235}}).todayOk,false);
assert.equal(decode({...today,daily:{...today.daily,end:now-1}}).todayOk,false);
assert.equal(decode({...today,onlineCount:4}).todayOk,false);
console.log("UI telemetry model tests passed");

// Exercise the settings screen's actual JavaScript functions with mocked
// FileIO and timer objects; this does not emulate QML rendering.
const ui = fs.readFileSync("app/ecoFlow/EcoFlowSettings.qml", "utf8");
let report = {host: "192.168.1.128", requestedHost: "", status: "ready"};
let request = "", writes = 0, timer = false;
const settingsContext = {
    Telemetry: context, entry: "", currentHost: "", pending: "",
    editing: false, serviceReady: false, message: "", messageKind: "neutral",
    settings: {read: () => JSON.stringify(report)},
    request: {write: s => {request = s; writes++;}, read: () => request},
    deadline: {restart: () => {timer = true;}, stop: () => {timer = false;}}
};
vm.createContext(settingsContext);
const binding = ui.match(/property bool canSave: ([\s\S]*?)\n    property string ink:/)[1];
Object.defineProperty(settingsContext, "canSave", {
    get: () => vm.runInContext(binding, settingsContext)
});
for (const name of ["refresh", "prepare", "edit", "submit"]) {
    const start = ui.indexOf("    function " + name + "(");
    const end = ui.indexOf("\n    }", start);
    assert.ok(start >= 0 && end > start);
    vm.runInContext(ui.slice(start, end + 6), settingsContext);
}
const u = settingsContext;
u.prepare();
assert.equal(u.entry, report.host);
assert.equal(u.canSave, false);
u.edit("192.168.1.999"); u.submit(); assert.equal(writes, 0);
u.edit("192.168.1.129");
assert.equal(u.canSave, true);
u.submit();
assert.equal(request, "192.168.1.129\n");
assert.equal(timer, true);
assert.equal(u.canSave, false);
u.edit("192.168.1.130");
assert.equal(u.entry, "192.168.1.129");
report = {...report, requestedHost: "192.168.1.129", status: "checking"};
u.refresh(); assert.equal(u.pending, "192.168.1.129");
report = {...report, status: "different-group"};
u.refresh(); assert.equal(u.currentHost, "192.168.1.128");
assert.equal(u.messageKind, "warning"); assert.equal(timer, false);
u.edit("192.168.1.130"); u.submit();
report = {host:"192.168.1.130", requestedHost:"192.168.1.130", status:"saved"};
u.refresh(); assert.equal(u.entry, "192.168.1.130");
assert.equal(u.messageKind, "success"); assert.equal(u.canSave, false);
assert.equal(u.editing, false);
// First setup is distinct from an unavailable service.
report = {host:"", requestedHost:"", status:"unconfigured"};
u.prepare();
assert.equal(u.serviceReady,true);
assert.equal(u.entry,"");
u.edit("192.168.1.128");
assert.equal(u.canSave,true);
u.submit();
report = {host:"", requestedHost:"192.168.1.128", status:"incomplete"};
u.refresh();
assert.equal(u.currentHost,"");
assert.equal(u.pending,"");
assert.equal(u.canSave,true);
u.submit();
report = {host:"192.168.1.128", requestedHost:"192.168.1.128", status:"saved"};
u.refresh();
assert.equal(u.currentHost,"192.168.1.128");
assert.equal(u.messageKind,"success");
report = {};
u.refresh();
u.edit("192.168.1.129");
assert.equal(u.serviceReady,false);
assert.equal(u.canSave,false);
assert.equal(decode({...d,result:"error",status:"unconfigured"}).status,"Set up in Settings");
console.log("Settings edit, first setup, validation and confirmation tests passed");

// Native Tile owns pointer handling, including press-and-hold to remove.
// Guard against adding a second pointer handler to the shared tile or card.
// This is a source-level regression check, not a Qt gesture simulation.
const tileQml = fs.readFileSync("app/ecoFlow/EcoFlowMetricTile.qml", "utf8");
const cardQml = fs.readFileSync("app/ecoFlow/EcoFlowMetricCard.qml", "utf8");
assert.match(tileQml, /\bTile\s*\{/);
assert.match(tileQml, /onClicked:\s*stage\.openFullscreen\(app\.overviewUrl\)/);
for (const qml of [tileQml, cardQml]) {
    assert.doesNotMatch(qml, /\b(?:MouseArea|TapHandler|PointerHandler|MultiPointTouchArea)\s*\{/);
}
const appQml = fs.readFileSync("app/ecoFlow/EcoFlowApp.qml", "utf8");
for (const [file, metric] of [["Soc","soc"],["Energy","energy"],["Power","power"],["Solar","solar"],["SolarToday","today"]]) {
    const name = "EcoFlow" + file + "Tile.qml";
    assert.ok(appQml.includes('registerMetric("' + name + '"'));
    assert.match(fs.readFileSync("app/ecoFlow/" + name, "utf8"),
                 new RegExp('EcoFlowMetricTile\\s*\\{\\s*metric:\\s*"' + metric + '"'));
}
console.log("Native tile input ownership and legacy widget registration checks passed");


// Exercise actual registration functions, including the metadata delivered
// to the firmware's fixed-width, resource-backed thumbnail component.
const registered = [];
const pickerContext = {
    registry: {registerWidget: (...args) => {registered.push(args); return "uid" + registered.length;}},
    Qt: {resolvedUrl: name => "file:///qmf/qml/apps/ecoFlow/" + name,
         createComponent: () => ({status: 3})},
    Component: {Ready: 1}, console, root: {}, overviewUrl: "EcoFlowOverview.qml",
    settingsFrameUrl: "EcoFlowSettingsFrame.qml", pickerBridge: null,
    pickerCategory: "general", pickerWidgets: []
};
function loadFunctions(source, names, context) {
    vm.createContext(context);
    for (const name of names) {
        const start = source.indexOf("    function " + name + "(");
        const end = source.indexOf("\n    }", start);
        assert.ok(start >= 0 && end > start);
        vm.runInContext(source.slice(start, end + 6), context);
    }
}
loadFunctions(appQml, ["init", "registerMetric", "refreshPicker"], pickerContext);
const expectedPicker = [
    ["EcoFlowSocTile.qml", "Battery %", "qrc:/tsc/solarPanel_bars.png", "battery", 310],
    ["EcoFlowPowerTile.qml", "Battery W", "qrc:/apps/statusUsage/drawables/tile_elec_thumb.svg", "power", 320],
    ["EcoFlowSolarTile.qml", "Solar W", "qrc:/tsc/solarPanel_now.png", "solar", 330],
    ["EcoFlowSolarTodayTile.qml", "Solar day", "qrc:/tsc/solarPanel_graph0.png", "today", 340],
    ["EcoFlowEnergyTile.qml", "Stored", "qrc:/tsc/solarPanel_kwh.png", "energy", 350]
];
function checkRegistration(category) {
    const pickerTiles = registered.filter(args => args[0] === "tile");
    assert.equal(pickerTiles.length, expectedPicker.length);
    for (const [i, [file, label, icon, key, weight]] of expectedPicker.entries()) {
        const [, url, owner, instance, meta] = pickerTiles[i];
        assert.equal(url, pickerContext.Qt.resolvedUrl(file));
        assert.equal(owner, pickerContext.root);
        assert.equal(instance, null);
        assert.equal(meta.thumbLabel, label);
        assert.ok(meta.thumbLabel.length <= 9);
        assert.equal(meta.thumbIcon, icon);
        assert.equal(meta.thumbIconVAlignment, "center");
        assert.equal(meta.thumbCategory, category);
        assert.equal(meta.thumbWeight, weight);
        assert.equal(meta.baseTileWeight, 10);
        assert.equal(pickerContext.pickerWidgets[i].key, key);
        assert.equal(pickerContext.pickerWidgets[i].uid, "uid" + (i + 3));
        const png = fs.readFileSync("app/ecoFlow/picker-" + key + ".png");
        assert.equal(png.readUInt32BE(16), 40);
        assert.equal(png.readUInt32BE(20), 40);
        assert.equal(png[25], 6); // RGBA PNG
    }
    assert.equal(new Set(pickerTiles.map(args => args[4].thumbLabel)).size, expectedPicker.length);
}
pickerContext.init();
checkRegistration("general"); // optional import unavailable
registered.length = 0;
pickerContext.pickerWidgets = [];
let refreshed = 0;
pickerContext.Qt.createComponent = () => ({status: 1, createObject: () => ({
    selectCategory: () => "tscEcoFlow", refreshIcons: () => refreshed++
})});
pickerContext.init();
checkRegistration("tscEcoFlow");
assert.equal(refreshed, 1);
console.log("Compact picker labels, resource fallbacks, order and stable tile URLs passed");

// Exercise the actual optional bridge against mock firmware objects.
// This verifies guard logic, not the physical device's QML import/runtime.
const bridgeQml = fs.readFileSync("app/ecoFlow/EcoFlowPicker.qml", "utf8");
const nativeCategories = {general: {weight: 1300, instance: undefined, name: "General"}};
const own = {}, foreign = {};
const images = expectedPicker.map(([, , , key]) => ({iconKey: key, status: 1, source: "file:///picker-" + key + ".png"}));
const bridgeContext = {
    HomeApp: {tileCategories: nativeCategories}, categoryKey: "tscEcoFlow", Image: {Ready: 1},
    icons: {count: images.length, itemAt: i => images[i]}
};
loadFunctions(bridgeQml, ["selectCategory", "readyIcon", "refreshIcons"], bridgeContext);
assert.equal(bridgeContext.selectCategory(), "general"); // no live picker
const generalInstance = {type: "general", addNewThumbnail() {}, thumbnailContainerChildren: [{clock: true}]};
nativeCategories.general.instance = generalInstance;
assert.equal(bridgeContext.selectCategory(), "tscEcoFlow");
assert.equal(nativeCategories.tscEcoFlow.name, "EcoFlow");
assert.equal(nativeCategories.general.instance, generalInstance);
assert.equal(bridgeContext.selectCategory(), "general"); // collision: no overwrite
const tile = (uid, owner) => ({tileWidgetInfo: {uid, context: owner}, iconSource: "qrc:/fallback"});
const good = tile("own", own), missing = tile("missing", own), other = tile("own", foreign), legacy = tile("legacy", own);
nativeCategories.tscEcoFlow.instance = {thumbnailContainerChildren: [good, missing, other, legacy]};
images[4].status = 3;
bridgeContext.refreshIcons("tscEcoFlow", [{uid:"own",key:"battery"},{uid:"legacy",key:"energy"}], own);
assert.equal(good.iconSource, "file:///picker-battery.png");
assert.equal(missing.iconSource, "qrc:/fallback");
assert.equal(other.iconSource, "qrc:/fallback");
assert.equal(legacy.iconSource, "qrc:/fallback");
images[4].status = 1;
bridgeContext.refreshIcons("tscEcoFlow", [{uid:"legacy",key:"energy"}], own);
assert.equal(legacy.iconSource, "file:///picker-energy.png");
nativeCategories.general.instance.thumbnailContainerChildren.push(tile("fallback", own));
bridgeContext.refreshIcons("general", [{uid:"fallback",key:"solar"}], own);
assert.equal(nativeCategories.general.instance.thumbnailContainerChildren[1].iconSource, "file:///picker-solar.png");
bridgeContext.refreshIcons("unknown", [], own);
console.log("Optional picker bridge category, collision, ownership and icon fallback tests passed");
