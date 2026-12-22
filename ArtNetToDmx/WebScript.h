#pragma once

#include <Arduino.h>

const char JS_CODE[] PROGMEM = R"js(
const $ = id => document.getElementById(id);
const theme = $('theme');
const root = document.documentElement;
const prefersDark = () => matchMedia('(prefers-color-scheme: dark)').matches;

function paintTheme() {
  if (!theme) return;
  const dark = root.dataset.theme ? root.dataset.theme === 'dark' : prefersDark();
  theme.textContent = dark ? '☀' : '☾';
  theme.setAttribute('aria-label', dark ? 'Switch to light theme' : 'Switch to dark theme');
}
if (theme) theme.addEventListener('click', () => {
  const dark = root.dataset.theme ? root.dataset.theme === 'dark' : prefersDark();
  root.dataset.theme = dark ? 'light' : 'dark';
  try { localStorage.setItem('theme', root.dataset.theme); } catch (_) {}
  paintTheme();
});
paintTheme();

const form = $('settings');
if (form) {
  const selection = name => form.elements.namedItem(name).value;
  const snapshot = () => new URLSearchParams(new FormData(form)).toString();
  let previousProtocol = Number(selection('protocol'));
  const initial = snapshot();

  function syncForm() {
    const protocol = Number(selection('protocol'));
    for (const port of 'ABC') {
      const universe = $('universe' + port);
      if (universe.value && protocol !== previousProtocol) {
        const translated = Number(universe.value) - Number(previousProtocol === 1) +
                           Number(protocol === 1);
        universe.value = String(Math.max(protocol === 1 ? 1 : 0,
                                          Math.min(protocol === 1 ? 63999 : 32767, translated)));
      }
      universe.min = protocol === 1 ? 1 : 0;
      universe.max = protocol === 1 ? 63999 : 32767;
      const input = universe.validity.valid ? universe.value : '—';
      $('patch' + port).textContent = protocol === 2
        ? `Art-Net U${input} / sACN U${input === '—' ? input : Number(input) + 1}`
        : `${protocol === 1 ? 'sACN' : 'Art-Net'} U${input}`;
    }
    previousProtocol = protocol;
    $('wifi').hidden = selection('network') !== '1';
    $('fixed').hidden = !$('static').checked;
    $('save').hidden = snapshot() === initial;
  }
  form.addEventListener('input', syncForm);
  form.addEventListener('change', syncForm);
  syncForm();
}

const live = document.querySelectorAll('[data-live]');
let pending = Promise.resolve();
for (const control of live) control.addEventListener('change', () => {
  if (control.type === 'radio' && !control.checked) return;
  const value = control.type === 'checkbox' ? Number(control.checked) : control.value;
  const body = new URLSearchParams({[control.name]: value});
  const state = $('live-state');
  state.textContent = 'Saving…';
  pending = pending.then(async () => {
    try {
      const response = await fetch('/live', {method: 'POST', body});
      if (!response.ok) throw new Error();
      state.textContent = 'Live';
      state.classList.remove('bad');
    } catch (_) {
      state.textContent = 'Save failed';
      state.classList.add('bad');
    }
  });
});
if (form) form.addEventListener('submit', event => {
  if (form.dataset.saving) return;
  event.preventDefault();
  form.dataset.saving = 'true';
  pending.then(() => form.requestSubmit());
});

const refresh = $('refresh');
if (refresh) {
  function drawNodes(nodes) {
    const list = $('nodes');
    list.replaceChildren();
    for (const node of nodes) {
      const item = document.createElement('li');
      const name = document.createElement(node.self ? 'span' : 'a');
      name.textContent = node.name || node.ip;
      name.className = 'nm';
      if (!node.self) name.href = 'http://' + node.ip + '/';
      else item.className = 'here';
      const ip = document.createElement('span');
      ip.className = 'ip';
      ip.textContent = node.ip;
      item.append(name, ip);
      list.append(item);
    }
  }
  async function readNodes(poll) {
    const response = await fetch(poll ? '/nodes?poll=1' : '/nodes', {cache: 'no-store'});
    if (!response.ok) throw new Error();
    return response.json();
  }
  async function discover() {
    refresh.disabled = true;
    refresh.classList.add('busy');
    $('discovery-status').textContent = 'Looking for Art-Net nodes…';
    try {
      const initial = await readNodes(true);
      drawNodes(initial.nodes);
      if (initial.polling) await new Promise(resolve => setTimeout(resolve, 650));
      const result = initial.polling ? await readNodes(false) : initial;
      drawNodes(result.nodes);
      $('discovery-status').textContent = result.nodes.length > 1
        ? 'Select a node to open its configuration.'
        : initial.polling ? 'No other Art-Net nodes found.' : 'Discovery is idle in this network mode.';
    } catch (_) {
      $('discovery-status').textContent = 'Could not refresh the node list.';
    } finally {
      refresh.disabled = false;
      refresh.classList.remove('busy');
    }
  }
  refresh.addEventListener('click', discover);
  discover();
}

const reconnect = $('reconnect');
if (reconnect) {
  let attempts = 0;
  async function probe() {
    try {
      const result = await fetch('/nodes', {cache: 'no-store'});
      if (!result.ok) throw new Error();
      location.replace('/');
    } catch (_) {
      if (++attempts < 40) setTimeout(probe, 1500);
      else reconnect.textContent = 'Read the new address on the OLED when the node is ready.';
    }
  }
  setTimeout(probe, 4000);
}
)js";
