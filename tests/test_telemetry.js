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
console.log("UI telemetry model tests passed");
