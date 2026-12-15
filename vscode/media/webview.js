(function () {
  const vscode = acquireVsCodeApi();
  const helpers = window.OptiEditorWebviewHelpers;
  const groupsHost = document.getElementById('groups');
  const empty = document.getElementById('empty');
  const status = document.getElementById('status');
  const save = document.getElementById('save');
  const menu = document.getElementById('menu');
  const actions = document.getElementById('actions');
  const groupNodes = new Map();
  const rowNodes = new Map();
  const localDrafts = new Map();
  let current;
  let currentSession;

  function identity(section, key) { return `${section.toLowerCase()}\0${key.toLowerCase()}`; }
  function send(type, row, value) {
    if (!current || !current.eligible || !current.visible) return;
    vscode.postMessage({ type, session: current.session, target: current.target, version: current.version,
      section: row.section, key: row.key, expected: row.value, value });
  }
  function element(tag, className, parent) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (parent) parent.appendChild(node);
    return node;
  }
  function placeAt(parent, node, index) {
    if (parent.children[index] !== node) parent.insertBefore(node, parent.children[index] || null);
  }
  function createRow(row) {
    const root = element('div', 'row');
    const label = element('span', 'key', root);
    const controlHost = element('div', 'control-host', root);
    const remove = element('button', 'remove', root);
    remove.type = 'button'; remove.textContent = '×'; remove.setAttribute('aria-label', `Remove ${row.section}.${row.key} from favorites`);
    const record = { root, label, controlHost, remove, control: null, row };
    remove.addEventListener('click', () => { localDrafts.delete(identity(record.row.section, record.row.key)); send('remove', record.row); });
    return record;
  }
  function controlFor(row, record) {
    const setting = row.setting;
    let control;
    let suggestionSelect;
    if (setting && (setting.optionsMode === 'closed' || setting.valueType === 'boolean')) {
      control = element('select');
      control.setAttribute('aria-label', `${row.section}.${row.key}`);
      for (const item of row.controlOptions || []) { const option = element('option', '', control); option.value = item.value; option.textContent = item.label; }
      helpers.showLiveValue(control, row.value);
      control.addEventListener('change', () => send('commit', record.row, control.value));
    } else {
      control = element('input'); control.type = 'text'; control.spellcheck = false;
      control.setAttribute('aria-label', `${row.section}.${row.key}`);
      if (setting && setting.optionsMode === 'suggestions') {
        suggestionSelect = element('select');
        suggestionSelect.setAttribute('aria-label', `${row.section}.${row.key} suggestions`);
        const placeholder = element('option', '', suggestionSelect);
        placeholder.value = ''; placeholder.textContent = 'Suggestions…';
        for (const suggestion of row.suggestions || []) {
          const option = element('option', '', suggestionSelect);
          option.value = suggestion; option.textContent = suggestion;
        }
        suggestionSelect.addEventListener('change', () => {
          helpers.commitSuggestionSelection(suggestionSelect, control, record.row, localDrafts, send, identity);
        });
      }
      control.value = row.value;
      control.addEventListener('input', () => {
        const id = identity(record.row.section, record.row.key);
        if (control.value === record.row.value) localDrafts.delete(id);
        else localDrafts.set(id, { expected: record.row.value, value: control.value });
        send('stage', record.row, control.value);
      });
      control.addEventListener('keydown', event => {
        if (event.key === 'Enter') { event.preventDefault(); localDrafts.delete(identity(record.row.section, record.row.key)); send('commit', record.row, control.value); }
        if (event.key === 'Escape') { event.preventDefault(); localDrafts.delete(identity(record.row.section, record.row.key)); send('discard', record.row); }
      });
    }
    return { control, suggestionSelect };
  }
  function render(state) {
    if (!state.eligible || state.session !== currentSession) localDrafts.clear();
    currentSession = state.session;
    current = state;
    const eligible = !!state.eligible && !!state.visible;
    save.disabled = !eligible;
    actions.disabled = !eligible;
    empty.hidden = eligible;
    empty.textContent = state.eligible ? 'Show the OptiEditor view to edit favorites.' : (state.message || 'Open a local OptiScaler.ini to edit favorites.');
    groupsHost.hidden = !eligible;
    status.textContent = state.status || '';
    if (!eligible) return;
    const draftMap = new Map((state.drafts || []).map(draft => [draft.identity, draft.value]));
    for (const draft of state.drafts || []) {
      const existing = localDrafts.get(draft.identity);
      if ((!existing || ![...rowNodes.values()].some(record => record.control === document.activeElement && identity(record.row.section, record.row.key) === draft.identity)) && draft.value !== draft.expected) {
        localDrafts.set(draft.identity, { expected: draft.expected, value: draft.value });
      }
    }
    const wantedGroups = new Set();
    const wantedRows = new Set();
    for (const [groupIndex, group] of (state.groups || []).entries()) {
      const groupId = group.section.toLowerCase();
      wantedGroups.add(groupId);
      let groupRecord = groupNodes.get(groupId);
      if (!groupRecord) {
        const root = element('section', 'group');
        const heading = element('h2', 'group-heading', root);
        const rows = element('div', 'rows', root);
        groupRecord = { root, heading, rows };
        groupNodes.set(groupId, groupRecord);
      }
      groupRecord.heading.textContent = group.section;
      placeAt(groupsHost, groupRecord.root, groupIndex);
      for (const [rowIndex, row] of group.rows.entries()) {
        const id = identity(row.section, row.key);
        wantedRows.add(id);
        let record = rowNodes.get(id);
        if (!record) { record = createRow(row); rowNodes.set(id, record); }
        record.row = row;
        record.label.textContent = row.key;
        record.remove.disabled = false;
        if (row.duplicate) {
          localDrafts.delete(id);
          record.controlHost.replaceChildren(); record.control = null; record.suggestionSelect = null;
          if (!record.duplicate) record.duplicate = element('span', 'duplicate', record.root);
          record.duplicate.textContent = 'Duplicate key — read-only';
        } else {
          if (record.duplicate) { record.duplicate.remove(); record.duplicate = null; }
          const useSelect = row.setting && (row.setting.optionsMode === 'closed' || row.setting.valueType === 'boolean');
          if (!record.control || ((record.control instanceof HTMLSelectElement) !== !!useSelect)) {
            record.controlHost.replaceChildren();
            const controls = controlFor(row, record);
            record.control = controls.control;
            record.suggestionSelect = controls.suggestionSelect;
            if (record.suggestionSelect) {
              const wrapper = element('div', 'suggestion-controls', record.controlHost);
              wrapper.appendChild(record.control); wrapper.appendChild(record.suggestionSelect);
            } else record.controlHost.appendChild(record.control);
          }
          record.control.disabled = false;
          if (record.suggestionSelect) record.suggestionSelect.disabled = false;
          let localDraft = localDrafts.get(id);
          if (localDraft && row.value !== localDraft.expected && row.value !== localDraft.value) {
            localDrafts.delete(id); localDraft = undefined;
          } else if (localDraft && row.value === localDraft.value) {
            localDrafts.delete(id); localDraft = undefined;
          }
          if (localDraft && row.value === localDraft.expected && !draftMap.has(id)) send('stage', row, localDraft.value);
          const shown = draftMap.get(id) ?? localDraft?.value ?? row.value;
          if (record.control !== document.activeElement || !localDraft) {
            record.control.value = shown;
          }
          if (record.control instanceof HTMLSelectElement) {
            helpers.showLiveValue(record.control, shown);
          }
        }
        placeAt(groupRecord.rows, record.root, rowIndex);
      }
    }
    for (const [id, record] of rowNodes) if (!wantedRows.has(id)) { record.root.remove(); rowNodes.delete(id); localDrafts.delete(id); }
    for (const [id, record] of groupNodes) if (!wantedGroups.has(id)) { record.root.remove(); groupNodes.delete(id); }
  }

  save.addEventListener('click', () => {
    if (current) {
      const drafts = [...rowNodes.values()]
        .filter(record => !record.row.duplicate && localDrafts.has(identity(record.row.section, record.row.key)))
        .map(record => ({ section: record.row.section, key: record.row.key, expected: localDrafts.get(identity(record.row.section, record.row.key)).expected, value: localDrafts.get(identity(record.row.section, record.row.key)).value }));
      vscode.postMessage({ type: 'save', session: current.session, target: current.target, version: current.version, drafts });
    }
  });
  actions.addEventListener('click', () => {
    menu.hidden = !menu.hidden;
    actions.setAttribute('aria-expanded', String(!menu.hidden));
  });
  menu.addEventListener('click', event => {
    const action = event.target.closest('[data-action]')?.dataset.action;
    if (action && current) {
      if (action === 'restore') localDrafts.clear();
      vscode.postMessage({ type: action, session: current.session, target: current.target, version: current.version });
    }
    menu.hidden = true;
    actions.setAttribute('aria-expanded', 'false');
  });
  window.addEventListener('keydown', event => {
    if (event.key === 'Escape' && !menu.hidden) { menu.hidden = true; actions.setAttribute('aria-expanded', 'false'); actions.focus(); }
  });
  window.addEventListener('message', event => { if (event.data && event.data.type === 'state') render(event.data); });
  vscode.postMessage({ type: 'ready' });
})();
