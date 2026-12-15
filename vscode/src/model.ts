import * as fs from 'node:fs';
import * as path from 'node:path';

export interface IniKey { section: string; key: string }
export interface IniEntry extends IniKey { value: string; valueStart: number; valueEnd: number; lineStart: number; lineEnd: number }
export interface SchemaOption { value: string; label: string }
export interface SchemaSetting {
  id: string; section: string; key: string; valueType: string; supportsAuto: boolean;
  minimum: number | null; maximum: number | null; input: string; optionsMode: string;
  options: SchemaOption[]; sourceReader: string;
}
export interface SchemaCatalog { schemaId: string; settingCount: number; settings: SchemaSetting[] }
export interface FavoriteRow extends IniKey {
  value: string; duplicate: boolean; favoriteIndex: number; setting?: SchemaSetting; controlOptions?: SchemaOption[]; suggestions?: string[];
}
export interface FavoriteGroup { section: string; rows: FavoriteRow[] }
export interface PendingEdit extends IniKey { expected: string; value: string }
export interface PreparedEdit extends PendingEdit { start: number; end: number }

export const DEFAULT_FAVORITES: IniKey[] = [
  { section: 'FrameGen', key: 'Enabled' }, { section: 'FrameGen', key: 'FGInput' },
  { section: 'FrameGen', key: 'FGOutput' }, { section: 'FrameGen', key: 'FGNvngxReplacement' },
  { section: 'Spoofing', key: 'Dxgi' }, { section: 'Plugins', key: 'LoadAsiPlugins' },
  { section: 'Plugins', key: 'LoadReshade' }, { section: 'Log', key: 'LogToFile' },
];
export const REPLACEMENT_SUGGESTIONS = ['auto', 'MFGUnlocker', 'XeFG_NVNGX', 'dlssg-to-xefg'];
export function isTargetFileName(fileName: string): boolean { return fileName.split(/[\\/]/).pop()?.toLowerCase() === 'optiscaler.ini'; }
export function isCurrentSession(message: { session?: unknown; target?: unknown; version?: unknown }, active: { session: string; target: string; version: number }): boolean {
  return message.session === active.session && message.target === active.target && message.version === active.version;
}
const space = (c: string): boolean => c === ' ' || c === '\t' || c === '\v' || c === '\f';
const trimIni = (value: string): string => value.replace(/^[ \t\v\f]+|[ \t\v\f]+$/g, '');
export const normalizeKey = (key: IniKey): string => `${key.section.toLowerCase()}\0${key.key.toLowerCase()}`;

export function optionsForControl(setting: SchemaSetting | undefined, currentValue: string): SchemaOption[] | undefined {
  if (!setting || (setting.optionsMode !== 'closed' && setting.valueType !== 'boolean')) return undefined;
  const options: SchemaOption[] = [];
  const addOption = (option: SchemaOption) => {
    if (!options.some(existing => existing.value.toLowerCase() === option.value.toLowerCase())) options.push(option);
  };
  if (setting.supportsAuto) addOption({ value: 'auto', label: 'auto' });
  for (const option of setting.options) addOption(option);
  if (setting.valueType === 'boolean') {
    addOption({ value: 'true', label: 'true' });
    addOption({ value: 'false', label: 'false' });
  }
  if (!options.some(option => option.value === currentValue)) {
    options.push({ value: currentValue, label: currentValue ? `${currentValue} (current)` : '(empty current)' });
  }
  return options;
}

export function suggestionsFor(setting: SchemaSetting | undefined): string[] | undefined {
  if (!setting || setting.optionsMode !== 'suggestions') return undefined;
  if (setting.key.toLowerCase() === 'fgnvngxreplacement') return [...REPLACEMENT_SUGGESTIONS];
  const suggestions = setting.options.map(option => option.value);
  if (setting.supportsAuto && !suggestions.some(value => value.toLowerCase() === 'auto')) suggestions.unshift('auto');
  return suggestions;
}

export function parseIni(text: string): IniEntry[] {
  const entries: IniEntry[] = [];
  let section = '';
  let lineStart = text.startsWith('\uFEFF') ? 1 : 0;
  while (lineStart <= text.length) {
    const newline = text.indexOf('\n', lineStart);
    const physicalEnd = newline < 0 ? text.length : newline;
    let lineEnd = physicalEnd;
    if (lineEnd > lineStart && text[lineEnd - 1] === '\r') lineEnd--;
    const line = text.slice(lineStart, lineEnd);
    const trimmed = trimIni(line);
    if (trimmed && !trimmed.startsWith(';') && !trimmed.startsWith('#')) {
      if (trimmed.startsWith('[')) {
        const close = trimmed.indexOf(']');
        if (close >= 0 && !trimIni(trimmed.slice(close + 1))) section = trimIni(trimmed.slice(1, close));
      } else {
        const equals = line.indexOf('=');
        if (equals >= 0) {
          const key = trimIni(line.slice(0, equals));
          if (key) {
            let valueStartInLine = equals + 1;
            while (valueStartInLine < line.length && space(line[valueStartInLine])) valueStartInLine++;
            let valueEndInLine = line.length;
            for (let i = valueStartInLine + 1; i < line.length; i++) {
              if ((line[i] === ';' || line[i] === '#') && space(line[i - 1])) { valueEndInLine = i; break; }
            }
            while (valueEndInLine > valueStartInLine && space(line[valueEndInLine - 1])) valueEndInLine--;
            entries.push({
              section, key, value: text.slice(lineStart + valueStartInLine, lineStart + valueEndInLine),
              valueStart: lineStart + valueStartInLine, valueEnd: lineStart + valueEndInLine,
              lineStart, lineEnd,
            });
          }
        }
      }
    }
    if (newline < 0) break;
    lineStart = newline + 1;
  }
  return entries;
}

export function sameIniKey(a: IniKey, b: IniKey): boolean { return normalizeKey(a) === normalizeKey(b); }
export function uniqueEntry(text: string, key: IniKey): IniEntry | undefined {
  const matches = parseIni(text).filter(entry => sameIniKey(entry, key));
  return matches.length === 1 ? matches[0] : undefined;
}
export function makeGroups(text: string, favorites: IniKey[], schema: SchemaCatalog): FavoriteGroup[] {
  const entries = parseIni(text);
  const order: string[] = [];
  for (const entry of entries) {
    const identity = entry.section.toLowerCase();
    if (!order.includes(identity)) order.push(identity);
  }
  const groups: FavoriteGroup[] = [];
  for (const identity of order) {
    const groupEntries = entries.filter(entry => entry.section.toLowerCase() === identity);
    const rows: FavoriteRow[] = [];
    for (const entry of groupEntries) {
      const favoriteIndex = favorites.findIndex(favorite => sameIniKey(favorite, entry));
      if (favoriteIndex < 0 || rows.some(row => sameIniKey(row, entry))) continue;
      const matches = entries.filter(candidate => sameIniKey(candidate, entry));
      const setting = schema.settings.find(candidate => candidate.section.toLowerCase() === identity && candidate.key.toLowerCase() === entry.key.toLowerCase());
      const value = matches.length === 1 ? entry.value : '';
      rows.push({ section: entry.section, key: entry.key, value, duplicate: matches.length !== 1, favoriteIndex, setting,
        controlOptions: matches.length === 1 ? optionsForControl(setting, value) : undefined,
        suggestions: suggestionsFor(setting) });
    }
    if (rows.length) groups.push({ section: groupEntries[0].section, rows });
  }
  return groups;
}

export function addFavorite(favorites: IniKey[], key: IniKey): IniKey[] {
  if (!key.section || !key.key || favorites.some(item => sameIniKey(item, key))) return favorites;
  return [...favorites, { section: key.section, key: key.key }];
}
export function removeFavorite(favorites: IniKey[], key: IniKey): IniKey[] { return favorites.filter(item => !sameIniKey(item, key)); }
export function initialFavorites(saved: unknown): IniKey[] {
  if (saved === undefined) return DEFAULT_FAVORITES.map(item => ({ ...item }));
  if (!Array.isArray(saved)) return [];
  return saved.filter((item): item is IniKey => !!item && typeof item === 'object' && typeof item.section === 'string' && !!item.section && typeof item.key === 'string' && !!item.key)
    .reduce<IniKey[]>((items, key) => addFavorite(items, key), []);
}

export function validateValue(value: string, setting?: SchemaSetting): string | undefined {
  if (/[\r\n\0]/.test(value)) return 'Values must be single-line text without NUL characters.';
  if (!value.length) return 'Enter a value.';
  if (value.length && (space(value[0]) || space(value[value.length - 1])) || /[ \t\v\f][;#]/.test(value)) return 'Leading/trailing whitespace and whitespace-prefixed inline comment markers cannot be represented as a literal value.';
  if (!setting) return undefined;
  if (setting.supportsAuto && value.toLowerCase() === 'auto') return undefined;
  if (setting.valueType === 'boolean') return /^(true|false)$/i.test(value) ? undefined : 'Enter true, false, or auto when supported.';
  if (setting.optionsMode === 'closed') {
    return setting.options.some(option => option.value.toLowerCase() === value.toLowerCase()) ? undefined : 'Choose one of the listed options.';
  }
  if (setting.valueType === 'integer') {
    if (setting.section.toLowerCase() === 'menu' && setting.key.toLowerCase().endsWith('shortcutkey')) {
      const validShortcut = value === '-1' || /^0x[0-9a-f]{1,2}$/i.test(value) || (/^\d+$/.test(value) && Number(value) <= 255);
      return validShortcut ? undefined : 'Enter -1, 0–255, or 0xNN.';
    }
    if (!/^[+-]?(?:\d+|0[xX][0-9a-fA-F]+)$/.test(value)) return 'Enter a whole number or a 0x-prefixed hexadecimal number.';
    const number = /^[-+]?0[xX]/.test(value) ? Number.parseInt(value.replace(/^([+-]?)0[xX]/, '$1'), 16) : Number(value);
    if (!Number.isSafeInteger(number)) return 'Enter a finite whole number in the supported range.';
    const minimum = setting.minimum ?? -2147483648;
    const maximum = setting.maximum ?? 2147483647;
    if (number < minimum || number > maximum) return `Enter a value from ${minimum} to ${maximum}.`;
  } else if (setting.valueType === 'double') {
    if (!/^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/.test(value) || !Number.isFinite(Number(value))) return 'Enter a finite number.';
    const number = Number(value);
    if (setting.minimum !== null && number < setting.minimum || setting.maximum !== null && number > setting.maximum) return `Enter a value from ${setting.minimum ?? '-∞'} to ${setting.maximum ?? '∞'}.`;
  }
  return undefined;
}

export function prepareBatch(text: string, drafts: PendingEdit[], schema: SchemaCatalog): { changes?: PreparedEdit[]; error?: string } {
  const changes: PreparedEdit[] = [];
  for (const draft of drafts) {
    const entry = uniqueEntry(text, draft);
    if (!entry || entry.value !== draft.expected) return { error: `${draft.section}.${draft.key} is stale or duplicated; no values were committed.` };
    const setting = schema.settings.find(item => item.section.toLowerCase() === draft.section.toLowerCase() && item.key.toLowerCase() === draft.key.toLowerCase());
    const invalid = validateValue(draft.value, setting);
    if (invalid) return { error: `${draft.section}.${draft.key}: ${invalid} No values were committed.` };
    if (draft.value !== draft.expected) changes.push({ ...draft, start: entry.valueStart, end: entry.valueEnd });
  }
  return { changes };
}

export function loadSchema(extensionPath: string): SchemaCatalog {
  const schema = JSON.parse(fs.readFileSync(path.join(extensionPath, 'schema', 'optiscaler-v10-master.json'), 'utf8')) as SchemaCatalog;
  if (schema.schemaId !== 'optiscaler.v10.master' || schema.settingCount !== schema.settings.length) throw new Error('The bundled OptiScaler V10 schema is invalid.');
  return schema;
}
