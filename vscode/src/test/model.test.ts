import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { addFavorite, DEFAULT_FAVORITES, initialFavorites, isCurrentSession, isTargetFileName, loadSchema, makeGroups, normalizeKey, parseIni, prepareBatch, removeFavorite, REPLACEMENT_SUGGESTIONS, sameIniKey, suggestionsFor, uniqueEntry, validateValue } from '../model';

const schema = loadSchema(path.resolve(__dirname, '../../../'));

test('default favorites seed only when state is absent; an empty saved set remains empty', () => {
  assert.deepEqual(initialFavorites(undefined), DEFAULT_FAVORITES);
  assert.deepEqual(initialFavorites([]), []);
  assert.deepEqual(initialFavorites([{ section: 'framegen', key: 'enabled' }, { section: 'FrameGen', key: 'Enabled' }]), [{ section: 'framegen', key: 'enabled' }]);
});

test('favorites add, remove and restore use case-insensitive section/key pairs', () => {
  const added = addFavorite([], { section: 'FrameGen', key: 'Enabled' });
  assert.equal(addFavorite(added, { section: 'framegen', key: 'enabled' }), added);
  assert.deepEqual(removeFavorite(added, { section: 'FRAMEGEN', key: 'ENABLED' }), []);
  assert.equal(DEFAULT_FAVORITES.length, 8);
  assert.equal(normalizeKey({ section: 'A', key: 'B' }), normalizeKey({ section: 'a', key: 'b' }));
  assert.equal(sameIniKey({ section: 'A', key: 'B' }, { section: 'a', key: 'b' }), true);
  assert.equal(sameIniKey({ section: 'A', key: 'B' }, { section: 'other', key: 'b' }), false);
});

test('parser keeps UTF-16 ranges exact across BOM, CRLF, comments, spaces, equals and Unicode', () => {
  const text = '\uFEFF; unknown\r\n[Främework]\r\n  Key  =  値=one two ; inline\r\nOther=#literal\n';
  const entries = parseIni(text);
  assert.equal(entries[0].section, 'Främework');
  assert.equal(entries[0].value, '値=one two');
  assert.equal(text.slice(entries[0].valueStart, entries[0].valueEnd), entries[0].value);
  const replaced = text.slice(0, entries[0].valueStart) + '新しい=値' + text.slice(entries[0].valueEnd);
  assert.equal(replaced, '\uFEFF; unknown\r\n[Främework]\r\n  Key  =  新しい=値 ; inline\r\nOther=#literal\n');
  assert.equal(entries[1].value, '#literal');
});

test('sections merge case-insensitively in first-seen order and duplicates are read-only rows', () => {
  const text = '[FrameGen]\nEnabled=true\n[Other]\nX=1\n[framegen]\nFGInput=DLSSG\nEnabled=false\n';
  const groups = makeGroups(text, [{ section: 'FRAMEGEN', key: 'enabled' }, { section: 'FrameGen', key: 'FGInput' }], schema);
  assert.deepEqual(groups.map(group => group.section), ['FrameGen']);
  assert.deepEqual(groups[0].rows.map(row => row.key), ['Enabled', 'FGInput']);
  assert.equal(groups[0].rows[0].duplicate, true);
  assert.equal(groups[0].rows[0].value, '');
});

test('closed controls retain exact case-variant and empty live values as current options', () => {
  const groups = makeGroups('[FrameGen]\nEnabled=TRUE\nFGInput=dlssg\nFGOutput=AUTO\n', [
    { section: 'FrameGen', key: 'Enabled' }, { section: 'FrameGen', key: 'FGInput' }, { section: 'FrameGen', key: 'FGOutput' },
  ], schema);
  for (const row of groups[0].rows) assert.ok(row.controlOptions?.some(option => option.value === row.value), `${row.key} should have an exact current option`);
  assert.equal(groups[0].rows.find(row => row.key === 'Enabled')?.controlOptions?.find(option => option.value === 'TRUE')?.label, 'TRUE (current)');
  assert.equal(groups[0].rows.find(row => row.key === 'FGInput')?.controlOptions?.find(option => option.value === 'dlssg')?.label, 'dlssg (current)');
  const empty = makeGroups('[FrameGen]\nEnabled=\n', [{ section: 'FrameGen', key: 'Enabled' }], schema)[0].rows[0];
  assert.equal(empty.value, '');
  assert.equal(empty.controlOptions?.find(option => option.value === '')?.label, '(empty current)');
});

test('unique key lookup distinguishes missing, duplicate, and section-qualified keys', () => {
  const text = '[A]\nK=one\n[B]\nK=two\n[A]\nOther=3\n';
  assert.equal(uniqueEntry(text, { section: 'a', key: 'k' })?.value, 'one');
  assert.equal(uniqueEntry(text, { section: 'B', key: 'K' })?.value, 'two');
  assert.equal(uniqueEntry(text, { section: 'A', key: 'absent' }), undefined);
  assert.equal(uniqueEntry('[A]\nK=1\n[a]\nk=2\n', { section: 'A', key: 'K' }), undefined);
});

test('bundled schema identity, closed options, boolean auto, numeric bounds and custom suggestions validate', () => {
  assert.equal(schema.schemaId, 'optiscaler.v10.master');
  assert.equal(schema.settingCount, schema.settings.length);
  const find = (id: string) => schema.settings.find(item => item.id === id)!;
  assert.equal(validateValue('AUTO', find('FrameGen.Enabled')), undefined);
  assert.equal(validateValue('maybe', find('FrameGen.Enabled')) !== undefined, true);
  assert.equal(validateValue('dlssg', find('FrameGen.FGInput')), undefined);
  assert.equal(validateValue('not-a-mode', find('FrameGen.FGInput')) !== undefined, true);
  assert.equal(validateValue('0x2D', find('Menu.ShortcutKey')), undefined);
  assert.equal(validateValue('-1', find('Menu.ShortcutKey')), undefined);
  assert.equal(validateValue('0', find('Menu.ShortcutKey')), undefined);
  assert.equal(validateValue('255', find('Menu.ShortcutKey')), undefined);
  assert.equal(validateValue('0xFF', find('Menu.ShortcutKey')), undefined);
  assert.notEqual(validateValue('-2', find('Menu.ShortcutKey')), undefined);
  assert.notEqual(validateValue('256', find('Menu.ShortcutKey')), undefined);
  assert.notEqual(validateValue('0x100', find('Menu.ShortcutKey')), undefined);
  assert.equal(validateValue('3.5', find('Menu.ShortcutKey')) !== undefined, true);
  assert.equal(validateValue('999999999999', find('Menu.ShortcutKey')) !== undefined, true);
  assert.equal(validateValue('1e999', find('Menu.FpsScale')) !== undefined, true);
  assert.equal(find('XeFG.InterpolationCount').maximum, null);
  assert.equal(validateValue('2147483647', find('XeFG.InterpolationCount')), undefined);
  assert.notEqual(validateValue('2147483648', find('XeFG.InterpolationCount')), undefined);
  assert.notEqual(validateValue('', find('FrameGen.FGNvngxReplacement')), undefined);
  assert.deepEqual(REPLACEMENT_SUGGESTIONS, ['auto', 'MFGUnlocker', 'XeFG_NVNGX', 'dlssg-to-xefg']);
  const groups = makeGroups('[FrameGen]\nFGNvngxReplacement=Nukems\n', [{ section: 'FrameGen', key: 'FGNvngxReplacement' }], schema);
  assert.deepEqual(groups[0].rows[0].suggestions, REPLACEMENT_SUGGESTIONS);
  assert.equal(validateValue('A custom provider', find('FrameGen.FGNvngxReplacement')), undefined);
  assert.deepEqual(suggestionsFor({ ...find('FrameGen.FGNvngxReplacement'), key: 'OtherProvider' }), ['auto', 'none', 'nukems', 'arturs', 'ffx', 'combo']);
  for (const setting of schema.settings.filter(item => item.optionsMode === 'closed')) {
    for (const option of setting.options) assert.equal(validateValue(option.value, setting), undefined, `${setting.id} should accept ${option.value}`);
    if (setting.supportsAuto) assert.equal(validateValue('auto', setting), undefined, `${setting.id} should accept auto`);
  }
});

test('batch staging prevalidates every value and rejects stale or invalid batches atomically', () => {
  const text = '[FrameGen]\nEnabled=auto\nFGInput=Upscaler\n';
  const invalid = prepareBatch(text, [
    { section: 'FrameGen', key: 'Enabled', expected: 'auto', value: 'true' },
    { section: 'FrameGen', key: 'FGInput', expected: 'Upscaler', value: 'not-a-choice' },
  ], schema);
  assert.equal(invalid.changes, undefined);
  assert.match(invalid.error || '', /No values were committed/);
  const stale = prepareBatch(text, [{ section: 'FrameGen', key: 'Enabled', expected: 'false', value: 'true' }], schema);
  assert.equal(stale.changes, undefined);
  const valid = prepareBatch(text, [{ section: 'FrameGen', key: 'Enabled', expected: 'auto', value: 'true' }], schema);
  assert.deepEqual(valid.changes?.map(change => [change.start, change.end, change.value]), [[text.indexOf('auto'), text.indexOf('auto') + 4, 'true']]);
});

test('session guard rejects stale version, URI, and prior A-to-B-to-A generations', () => {
  const active = { session: '3:file:///A/OptiScaler.ini', target: 'file:///A/OptiScaler.ini', version: 8 };
  assert.equal(isCurrentSession({ ...active }, active), true);
  assert.equal(isCurrentSession({ ...active, version: 7 }, active), false);
  assert.equal(isCurrentSession({ ...active, target: 'file:///B/OptiScaler.ini' }, active), false);
  assert.equal(isCurrentSession({ ...active, session: '5:file:///A/OptiScaler.ini' }, active), false);
});

test('literal values reject parser-changing delimiters but unknown keys remain strings', () => {
  assert.equal(validateValue('text\nmore'), 'Values must be single-line text without NUL characters.');
  assert.equal(validateValue('leading ' ) !== undefined, true);
  assert.equal(validateValue('text ;comment') !== undefined, true);
  assert.equal(validateValue('a=b;literal'), undefined);
  assert.equal(validateValue('future value', undefined), undefined);
});

test('only the actual OptiScaler.ini basename is targeted', () => {
  assert.equal(isTargetFileName('/game/OptiScaler.ini'), true);
  assert.equal(isTargetFileName('C:\\game\\OPTISCALER.INI'), true);
  assert.equal(isTargetFileName('/game/Other.ini'), false);
  assert.equal(isTargetFileName('OptiScaler.ini.generated'), false);
});

test('editor title actions are restricted to local OptiScaler.ini and use the supported regex flag', () => {
  const manifest = JSON.parse(fs.readFileSync(path.resolve(__dirname, '../../package.json'), 'utf8'));
  const actions = manifest.contributes.menus['editor/title'];
  assert.equal(actions.length, 2);
  for (const action of actions) {
    assert.match(action.when, /resourceScheme == file/);
    assert.ok(action.when.includes('resourceFilename =~ /^OptiScaler\\.ini$/i'));
    assert.doesNotMatch(action.when, /\(\?i\)/);
  }
});
