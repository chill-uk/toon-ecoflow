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
        todayOk: false, today: "--", dayStart: 0, dayEnd: 0, todayWh: 0, partial: true, history: [],
        topologyOk: false, online: "--", age: "--", solar: "--",
        soc: "--", stored: "--", capacity: "--", batteryPower: "--", level: 0 }
}
function decode(text, now) {
    var d
    try { d = JSON.parse(String(text)) } catch (e) { return empty("No data") }
    if (!d || d.schemaVersion !== 1) return empty("No data")
    if (!fresh(d.sampledAt, now)) return empty("Data stale")
    if (d.result !== "ok") return empty(d.status === "unconfigured" ? "Set up in Settings" : "Read failed")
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
    var day = d.daily
    if (day && /^(baseline|advanced|unchanged|reset-confirmed)$/.test(d.status) &&
        numberIn(day.start, 1577836800, d.sampledAt) &&
        numberIn(day.end - day.start, 82800, 90000) &&
        numberIn(day.end, now + 1, now + 90000) &&
        d.sampledAt < day.end && typeof day.partial === "boolean" &&
        numberIn(d.adjustedSolarWh, 0, 2147483647) &&
        numberIn(day.wh, 0, d.adjustedSolarWh) && day.wh % 1 === 0) {
        m.todayOk = true
        m.todayWh = day.wh
        m.today = (day.wh / 1000).toFixed(2)
        m.dayStart = day.start
        m.dayEnd = day.end
        m.sampledAt = d.sampledAt
        m.partial = day.partial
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
        var watts = Math.round(b.powerW)
        m.batteryPower = (watts > 0 ? "+" : "") + watts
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

// RAM-only cumulative history: one actual reading per elapsed local-day hour.
function addPoint(history, m) {
    var points = history.slice(0)
    if (!m.todayOk) return points
    var slot = Math.floor((m.sampledAt - m.dayStart) / 3600)
    if (slot < 0 || slot >= 25) return points
    points[slot] = m.todayWh
    return points
}
