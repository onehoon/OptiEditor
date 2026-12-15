import * as vscode from 'vscode';
import { IniKey, SchemaSetting, parseIni, sameIniKey, validateValue } from './model';

export interface EditResult { ok: boolean; message?: string }

export async function applyValueToEditor(editor: vscode.TextEditor, key: IniKey, expected: string, value: string, setting?: SchemaSetting): Promise<EditResult> {
  const document = editor.document;
  const matches = parseIni(document.getText()).filter(entry => sameIniKey(entry, key));
  if (!matches.length) return { ok: false, message: 'The key is no longer present in the active document.' };
  if (matches.length !== 1) return { ok: false, message: 'The key has duplicate entries; no value was changed.' };
  const entry = matches[0];
  if (entry.value !== expected) return { ok: false, message: 'The value changed in the active document. Review it and try again.' };
  const invalid = validateValue(value, setting);
  if (invalid) return { ok: false, message: invalid };
  if (value === expected) return { ok: true };
  const range = new vscode.Range(document.positionAt(entry.valueStart), document.positionAt(entry.valueEnd));
  const accepted = await editor.edit(builder => builder.replace(range, value), { undoStopBefore: true, undoStopAfter: true });
  return accepted ? { ok: true } : { ok: false, message: 'VS Code rejected the edit. The document may be read-only.' };
}

export async function saveDocument(document: vscode.TextDocument): Promise<EditResult> {
  try {
    return await document.save() ? { ok: true } : { ok: false, message: 'VS Code could not save the active document.' };
  } catch (error) {
    return { ok: false, message: `VS Code could not save the active document: ${String(error)}` };
  }
}
