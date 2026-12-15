const assert = require('node:assert/strict');
const test = require('node:test');
const { commitSuggestionSelection, showLiveValue } = require('../media/webview-helpers.js');

test('case-variant current values are added exactly and selected without normalization', () => {
  const select = {
    options: [{ value: 'true', label: 'true' }],
    add(option) { this.options.push(option); },
    value: '',
  };
  showLiveValue(select, 'TRUE', (label, value) => ({ label, value }));
  assert.ok(select.options.some(option => option.value === 'TRUE'));
  assert.equal(select.value, 'TRUE');
});

test('suggestion selection immediately commits, updates the input, and clears its draft', () => {
  const select = { value: 'XeFG_NVNGX', selectedIndex: 2 };
  const input = { value: 'custom draft' };
  const row = { section: 'FrameGen', key: 'FGNvngxReplacement', value: 'auto' };
  const id = `${row.section.toLowerCase()}\0${row.key.toLowerCase()}`;
  const drafts = new Map([[id, { expected: 'auto', value: 'custom draft' }]]);
  const messages = [];
  const changed = commitSuggestionSelection(select, input, row, drafts, (...message) => messages.push(message), (section, key) => `${section.toLowerCase()}\0${key.toLowerCase()}`);
  assert.equal(changed, true);
  assert.equal(input.value, 'XeFG_NVNGX');
  assert.equal(drafts.has(id), false);
  assert.deepEqual(messages, [['commit', row, 'XeFG_NVNGX']]);
  assert.equal(select.selectedIndex, 0);
});

test('the suggestion placeholder does not commit or clear staged input', () => {
  const select = { value: '', selectedIndex: 0 };
  const input = { value: 'custom draft' };
  const row = { section: 'FrameGen', key: 'FGNvngxReplacement', value: 'auto' };
  const id = `${row.section.toLowerCase()}\0${row.key.toLowerCase()}`;
  const draft = { expected: 'auto', value: 'custom draft' };
  const drafts = new Map([[id, draft]]);
  const messages = [];
  const changed = commitSuggestionSelection(select, input, row, drafts, (...message) => messages.push(message), (section, key) => `${section.toLowerCase()}\0${key.toLowerCase()}`);
  assert.equal(changed, false);
  assert.equal(input.value, 'custom draft');
  assert.equal(drafts.get(id), draft);
  assert.deepEqual(messages, []);
});
