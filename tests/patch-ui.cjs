// Run with node tests/patch-ui.cjs. Exercise the actual embedded form handler.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const header = fs.readFileSync(__dirname + '/../ArtNetToDmx/WebScript.h', 'utf8');
const script = header.split('R"js(')[1].split(')js"')[0];
new vm.Script(script);

const ports = [...'ABC'];
const controls = { protocol: {value:'0'}, network: {value:'0'}, static:{}, wifi:{}, fixed:{}, save:{} };
const handlers = {};
controls.settings = {
  elements: { namedItem: id => controls[id] },
  addEventListener: (type, handler) => { handlers[type] = handler; }
};
for (const port of ports) {
  controls['universe' + port] = {value:'0', validity:{valid:true}};
  controls['patch' + port] = {};
}
const values = () => ports.map(port => controls['universe' + port].value);
const labels = () => ports.map(port => controls['patch' + port].textContent);
vm.runInNewContext(script.slice(0, script.indexOf('const live =')), {
  document: {getElementById: id => controls[id]}, URLSearchParams,
  FormData: class { *[Symbol.iterator]() {
    for (const id of ['protocol', ...ports.map(p => 'universe' + p)]) yield [id, controls[id].value];
  } }
});
assert.equal(controls.save.hidden, true);
function check(inputs, mode, expected) {
  ports.forEach((port, i) => { controls['universe' + port].value = String(inputs[i]); });
  controls.protocol.value = String(mode);
  handlers.change();
  assert.deepEqual(labels(), expected);
}
check([7,7,7], 0, Array(3).fill('Art-Net U7'));
assert.equal(controls.save.hidden, false);
check([0,5,32767], 1, ['sACN U1','sACN U6','sACN U32768']);
check([1,1,63999], 2, ['Art-Net U0 / sACN U1','Art-Net U0 / sACN U1','Art-Net U32767 / sACN U32768']);
check([0,0,0], 0, Array(3).fill('Art-Net U0'));
assert.equal(controls.save.hidden, true);
