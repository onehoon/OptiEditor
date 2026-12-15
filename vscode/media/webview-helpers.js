(function (root, factory) {
  const helpers = factory();
  root.OptiEditorWebviewHelpers = helpers;
  if (typeof module === 'object' && module.exports) module.exports = helpers;
})(globalThis, function () {
  function showLiveValue(select, raw, makeOption) {
    if (!Array.from(select.options).some(option => option.value === raw)) {
      const create = makeOption || ((label, value) => new Option(label, value));
      select.add(create(raw ? `${raw} (current)` : '(empty current)', raw));
    }
    select.value = raw;
  }

  function commitSuggestionSelection(select, input, row, drafts, send, identity) {
    const value = select.value;
    if (!value) return false;
    input.value = value;
    drafts.delete(identity(row.section, row.key));
    send('commit', row, value);
    select.selectedIndex = 0;
    return true;
  }

  return { showLiveValue, commitSuggestionSelection };
});
