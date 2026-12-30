// SPDX-License-Identifier: MIT
// Qt 5 / ES5 compatible; deliberately independent of the Toon UI runtime.
var staleSeconds = 180
function numberIn(x, low, high) {
    return typeof x === "number" && isFinite(x) && x >= low && x <= high
}
function fresh(timestamp, now) {
    return numberIn(timestamp, 1, now + 5) && now - timestamp <= staleSeconds
}
function empty(reason) {
    return { status: reason, solarOk: false, batteryOk: false, energyOk: false,
        topologyOk: false, online: "--", age: "--", solar: "--",
        soc: "--", stored: "--", capacity: "--", batteryPower: "--", level: 0 }
}
function decode(text, now) {
    var d
    try { d = JSON.parse(String(text)) } catch (e) { return empty("No data") }
    if (!d || d.schemaVersion !== 1) return empty("No data")
    if (!fresh(d.sampledAt, now)) return empty("Data stale")
    if (d.result !== "ok") return empty("Read failed")
    if (!numberIn(d.onlineCount, 0, 65535) || !numberIn(d.deviceCount, 1, 65535) ||
        d.onlineCount % 1 || d.deviceCount % 1 || d.onlineCount > d.deviceCount)
        return empty("Invalid data")
    var m = empty("Live")
    m.online = d.onlineCount + "/" + d.deviceCount
    m.age = Math.max(0, Math.floor(now - d.sampledAt)) + "s ago"
    m.topologyOk = d.onlineCount === d.deviceCount && d.status !== "topology-changed"
    if (!m.topologyOk) { m.status = "Incomplete group"; return m }
    if (numberIn(d.pvPowerW, 0, 100000)) {
        m.solarOk = true
        m.solar = String(Math.round(d.pvPowerW))
    }
    var b = d.battery
    if (b && b.status === "ok" && fresh(b.sampledAt, now) &&
        numberIn(b.socPercent, 0, 100) &&
        numberIn(b.powerW, -100000, 100000)) {
        m.batteryOk = true
        m.soc = String(Math.round(b.socPercent))
        m.level = b.socPercent / 100
        if (numberIn(b.fullCapacityWh, 1, 10000000) &&
            numberIn(b.estimatedStoredWh, 0, b.fullCapacityWh)) {
            m.energyOk = true
            m.stored = (b.estimatedStoredWh / 1000).toFixed(2)
            m.capacity = (b.fullCapacityWh / 1000).toFixed(2)
        }
        m.batteryPower = (b.powerW > 0 ? "+" : "") + Math.round(b.powerW)
    }
    if (!m.solarOk && !m.batteryOk) m.status = "Invalid data"
    else if (!m.batteryOk) m.status = "Battery unavailable"
    else if (!m.solarOk) m.status = "Solar unavailable"
    return m
}

function validIPv4(value) {
    if (/[^0-9.]/.test(String(value))) return false
    var parts = String(value).split(".")
    if (parts.length !== 4) return false
    for (var i = 0; i < 4; i++) {
        if (!/^(0|[1-9][0-9]{0,2})$/.test(parts[i]) || Number(parts[i]) > 255) return false
    }
    return true
}
