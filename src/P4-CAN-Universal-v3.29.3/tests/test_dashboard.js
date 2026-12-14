const assert = require('assert').strict;
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const html = fs.readFileSync(path.join(__dirname, '../dashboard_source.html'), 'utf8');
const scripts = [...html.matchAll(/<script\b[^>]*>([\s\S]*?)<\/script>/gi)].map(match => match[1]);
const dashboard = scripts.find(script => script.includes('function renderHome()'));
assert.ok(dashboard, 'Dashboard script is missing');

const ids = [...html.matchAll(/\sid="([^"]+)"/g)].map(match => match[1]);
const elements = new Map(ids.map(id => [id, {
  disabled: false, textContent: '', className: '', dataset: {}, style: {},
  classList: { toggle() {} }, setAttribute() {}
}]));
const get = id => elements.get(id) || null;
const document = {
  readyState: 'loading',
  addEventListener() {},
  getElementById: get,
  querySelectorAll: () => [],
  activeElement: get('battInit')
};

const end = dashboard.lastIndexOf('})();');
assert.ok(end >= 0, 'Dashboard script wrapper is missing');
const hooks = `this.dashboardTest = {
  renderHome(bms, snapshot = {}) {
    S.bms = bms;
    S.snap = snapshot;
    renderHome();
  },
  renderSetup(profile, turn) {
    setupSelected = profile;
    setupTurn = turn;
    renderSetup();
  },
  renderAbout(stats) {
    S.sys = stats;
    renderAbout();
  }
};`;
const context = { document };
vm.runInNewContext(dashboard.slice(0, end) + hooks + dashboard.slice(end), context);
const app = context.dashboardTest;

app.renderHome({ seen: true, online: true, socUI: 0, rangeKm: 0 });
assert.equal(get('socV').textContent, '—');
assert.equal(get('rangeV').textContent, '—');
app.renderHome({ seen: true, has292: true, socUI: 0, rangeKm: 0 });
assert.equal(get('socV').textContent, '0.0');
assert.equal(get('rangeV').textContent, '—');
app.renderHome({ seen: true, has33A: true, socUI: 0, rangeKm: 250 });
assert.equal(get('socV').textContent, '—');
assert.equal(get('rangeV').textContent, '250');

app.renderHome({ fullPackValid: true, fullPackKwh: 50, initialFullPackManualValid: true, initialFullPackManualKwh: 1 });
assert.match(get('battSaved').textContent, /1\.0 kWh$/);
assert.equal(get('battSohV').textContent, '100.0');

const cantraffic = {
  can1TrafficSeen: true, can1TrafficOnline: true, can1RxCount: 101, can1TrafficAgeMs: 10,
  can2TrafficSeen: true, can2TrafficOnline: false, can2RxCount: 202, can2TrafficAgeMs: 5000,
  can3TrafficSeen: true, can3TrafficOnline: true, can3RxCount: 303, can3TrafficAgeMs: 20
};
app.renderHome({}, { cantraffic });
assert.equal(get('bus1Val').textContent, 'RX 101 · 10 ms');
assert.equal(get('bus2Dot').className, 'dot warn');
assert.equal(get('bus3Val').textContent, 'RX 303 · 20 ms');

for (const profile of [1, 2, 3, 4, 5]) {
  app.renderSetup(profile, 0);
  assert.equal(get('setupSave').disabled, profile === 4);
}
app.renderSetup(4, 2);
assert.equal(get('setupSave').disabled, false);

app.renderAbout({ fwVersion: 'test-firmware', hostedC6Version: 'test-hosted' });
assert.equal(get('aboutKernel').textContent, 'test-firmware');
assert.equal(get('aboutHosted').textContent, 'test-hosted');
console.log('PASS: BMS values, capacity boundary, three CAN indicators, profile selection and version display');
