import * as crypto from 'node:crypto';
import * as path from 'node:path';
import * as vscode from 'vscode';
import { applyValueToEditor, saveDocument } from './documentEditing';
import { addFavorite, DEFAULT_FAVORITES, FavoriteGroup, IniKey, initialFavorites, isCurrentSession, isTargetFileName, loadSchema, makeGroups, normalizeKey, parseIni, prepareBatch, removeFavorite, sameIniKey, SchemaCatalog, SchemaSetting, uniqueEntry } from './model';

interface Draft { key: IniKey; expected: string; value: string }
interface WireMessage { type?: unknown; session?: unknown; target?: unknown; version?: unknown; section?: unknown; key?: unknown; expected?: unknown; value?: unknown; drafts?: unknown }
interface ExtensionApi { applyValueToEditor: typeof applyValueToEditor; saveDocument: typeof saveDocument }
const FAVORITES_KEY = 'optieditor.favorites.v1';

function isIniDocument(document: vscode.TextDocument | undefined): document is vscode.TextDocument {
  const activeTab = vscode.window.tabGroups.activeTabGroup.activeTab;
  return !!document && !(activeTab?.input instanceof vscode.TabInputTextDiff) && document.uri.scheme === 'file' && !document.isUntitled && isTargetFileName(path.basename(document.uri.fsPath));
}
function isKey(value: unknown): value is IniKey {
  if (!value || typeof value !== 'object') return false;
  const item = value as Record<string, unknown>;
  return typeof item.section === 'string' && !!item.section && typeof item.key === 'string' && !!item.key;
}
function settingFor(schema: SchemaCatalog, key: IniKey): SchemaSetting | undefined {
  return schema.settings.find(item => item.section.toLowerCase() === key.section.toLowerCase() && item.key.toLowerCase() === key.key.toLowerCase());
}
function nonce(): string { return crypto.randomBytes(18).toString('base64'); }

class FavoritesProvider implements vscode.WebviewViewProvider {
  private view?: vscode.WebviewView;
  private favorites: IniKey[];
  private drafts = new Map<string, Draft>();
  private targetUri?: string;
  private targetGeneration = 0;
  private queue: Promise<void> = Promise.resolve();
  private status = '';

  constructor(private readonly context: vscode.ExtensionContext, private readonly schema: SchemaCatalog, private readonly output: vscode.OutputChannel) {
    const saved = context.globalState.get<unknown>(FAVORITES_KEY);
    this.favorites = initialFavorites(saved);
    if (saved === undefined) void context.globalState.update(FAVORITES_KEY, this.favorites);
  }

  resolveWebviewView(view: vscode.WebviewView): void {
    this.view = view;
    const media = vscode.Uri.joinPath(this.context.extensionUri, 'media');
    view.webview.options = { enableScripts: true, localResourceRoots: [media] };
    view.webview.html = this.html(view.webview);
    const listeners: vscode.Disposable[] = [];
    listeners.push(view.webview.onDidReceiveMessage(message => this.enqueue(() => this.handleMessage(message as WireMessage))));
    listeners.push(view.onDidChangeVisibility(() => this.publish()));
    listeners.push(view.onDidDispose(() => {
      if (this.view === view) this.view = undefined;
      for (const listener of listeners) listener.dispose();
    }));
    this.context.subscriptions.push(new vscode.Disposable(() => listeners.forEach(listener => listener.dispose())));
    this.publish();
  }

  async open(): Promise<void> {
    await vscode.commands.executeCommand('workbench.view.extension.optieditor');
    this.view?.show(true);
    this.publish();
  }

  async addCurrent(): Promise<void> {
    const editor = vscode.window.activeTextEditor;
    if (!editor || !isIniDocument(editor.document)) return this.setStatus('Open a local OptiScaler.ini and place the caret on a setting.');
    const offset = editor.document.offsetAt(editor.selection.active);
    const entry = parseIni(editor.document.getText()).find(item => offset >= item.lineStart && offset <= item.lineEnd);
    if (!entry) return this.setStatus('Place the caret on an INI setting line.');
    await this.addFavorite(entry);
  }

  refresh(): void { this.reconcileDrafts(); this.publish(); }

  private enqueue(action: () => Promise<void>): void {
    this.queue = this.queue.then(action).catch(error => this.setStatus(`Operation failed: ${String(error)}`));
  }

  private activeTarget(): { editor: vscode.TextEditor; uri: string; session: string } | undefined {
    const editor = vscode.window.activeTextEditor;
    if (!editor || !isIniDocument(editor.document) || !this.view?.visible) return undefined;
    const uri = editor.document.uri.toString();
    if (this.targetUri !== uri) {
      this.targetUri = uri;
      this.targetGeneration++;
      this.drafts.clear();
    }
    return { editor, uri, session: `${this.targetGeneration}:${uri}` };
  }

  private synchronizeTarget(): void {
    const editor = vscode.window.activeTextEditor;
    const uri = editor && isIniDocument(editor.document) ? editor.document.uri.toString() : undefined;
    if (uri !== this.targetUri) {
      this.targetUri = uri;
      this.targetGeneration++;
      this.drafts.clear();
    }
  }

  private reconcileDrafts(): void {
    this.synchronizeTarget();
    const editor = vscode.window.activeTextEditor;
    if (!editor || !isIniDocument(editor.document)) return;
    const text = editor.document.getText();
    for (const [identity, draft] of this.drafts) {
      const entry = uniqueEntry(text, draft.key);
      if (!entry || entry.value !== draft.expected) {
        this.drafts.delete(identity);
        this.status = `${draft.key.section}.${draft.key.key} changed or became ambiguous; its staged value was discarded.`;
      }
    }
  }

  private async publish(): Promise<void> {
    this.synchronizeTarget();
    if (!this.view) return;
    const editor = vscode.window.activeTextEditor;
    if (!editor || !isIniDocument(editor.document)) {
      await this.view.webview.postMessage({ type: 'state', eligible: false, message: 'Open a local OptiScaler.ini to edit favorites.' });
      return;
    }
    const groups: FavoriteGroup[] = makeGroups(editor.document.getText(), this.favorites, this.schema);
    const drafts = [...this.drafts.values()].map(draft => ({ ...draft, identity: normalizeKey(draft.key) }));
    await this.view.webview.postMessage({
      type: 'state', eligible: true, visible: this.view.visible,
      target: editor.document.uri.toString(), session: `${this.targetGeneration}:${editor.document.uri.toString()}`,
      version: editor.document.version, groups, drafts, status: this.status,
    });
  }

  private async handleMessage(message: WireMessage): Promise<void> {
    if (message.type === 'ready') return this.publish();
    const active = this.activeTarget();
    if (!active || !isCurrentSession(message, { session: active.session, target: active.uri, version: active.editor.document.version })) {
      this.setStatus('The active document changed. Reopen the view or try again.'); return;
    }
    if (message.type === 'restore') {
      this.favorites = DEFAULT_FAVORITES.map(item => ({ ...item }));
      this.drafts.clear();
      await this.persist(); this.status = 'Default favorites restored.'; return this.publish();
    }
    if (message.type === 'add') return this.addFromPicker();
    if (message.type === 'remove' && isKey({ section: message.section, key: message.key })) {
      const key = { section: message.section as string, key: message.key as string };
      this.favorites = removeFavorite(this.favorites, key);
      this.drafts.delete(normalizeKey(key));
      await this.persist(); this.status = 'Favorite removed. The INI key was not changed.'; return this.publish();
    }
    if (message.type === 'save') {
      if (!this.matchesDraftPayload(message.drafts)) { this.setStatus('The staged values changed. Review them before saving.'); return; }
      return this.save(active.editor, active.uri);
    }
    const key = { section: message.section as string, key: message.key as string };
    if (typeof message.section !== 'string' || typeof message.key !== 'string' || !this.favorites.some(item => sameIniKey(item, key))) {
      this.setStatus('That setting is no longer a favorite.'); return;
    }
    const identity = normalizeKey(key);
    const entry = uniqueEntry(active.editor.document.getText(), key);
    if (!entry) { this.drafts.delete(identity); this.setStatus('The setting is missing or duplicated; no value was changed.'); return; }
    const expected = typeof message.expected === 'string' ? message.expected : '';
    if (entry.value !== expected) { this.drafts.delete(identity); this.setStatus('The setting changed in the document. Review its live value and try again.'); return; }
    if (message.type === 'stage') {
      if (typeof message.value !== 'string') return;
      if (message.value === expected) this.drafts.delete(identity);
      else this.drafts.set(identity, { key, expected, value: message.value });
      this.status = '';
      return this.publish();
    }
    if (message.type === 'discard') {
      this.drafts.delete(identity); this.status = 'Pending value discarded.'; return this.publish();
    }
    if (message.type === 'commit' && typeof message.value === 'string') {
      this.drafts.delete(identity);
      const result = await applyValueToEditor(active.editor, key, expected, message.value, settingFor(this.schema, key));
      this.status = result.ok ? 'Buffer updated. Use Save to write it to disk.' : result.message ?? 'The value was not changed.';
      if (!result.ok) this.logFailure(result.message ?? 'Value was not changed.');
      return this.publish();
    }
  }

  private async save(editor: vscode.TextEditor, uri: string): Promise<void> {
    if (vscode.window.activeTextEditor !== editor || !this.view?.visible || editor.document.uri.toString() !== uri) {
      this.setStatus('The active document changed; Save was cancelled.'); return;
    }
    const prepared = prepareBatch(editor.document.getText(), [...this.drafts.values()].map(draft => ({ ...draft.key, expected: draft.expected, value: draft.value })), this.schema);
    if (!prepared.changes) { this.setStatus(prepared.error ?? 'Staged values are invalid; no values were committed.'); return; }
    if (vscode.window.activeTextEditor !== editor || editor.document.uri.toString() !== uri) {
      this.setStatus('The active document changed; Save was cancelled.'); return;
    }
    if (prepared.changes.length) {
      const rangeChanges = prepared.changes.map(change => ({ ...change, range: new vscode.Range(editor.document.positionAt(change.start), editor.document.positionAt(change.end)) }));
      const accepted = await editor.edit(builder => { for (const change of rangeChanges) builder.replace(change.range, change.value); }, { undoStopBefore: true, undoStopAfter: true });
      if (!accepted) { this.setStatus('VS Code rejected the staged edits. The document may be read-only; no values were committed.'); this.logFailure(this.status); return; }
    }
    this.drafts.clear();
    if (vscode.window.activeTextEditor !== editor || !this.view?.visible || editor.document.uri.toString() !== uri) {
      this.status = 'The active document changed before disk save. The original buffer has the committed values but was not saved.';
      await this.publish(); return;
    }
    const result = await saveDocument(editor.document);
    this.status = result.ok ? 'Document saved.' : result.message ?? 'Save failed.';
    if (!result.ok) this.logFailure(this.status);
    await this.publish();
  }

  private matchesDraftPayload(payload: unknown): boolean {
    if (!Array.isArray(payload) || payload.length !== this.drafts.size) return false;
    const requested = new Map<string, Draft>();
    for (const item of payload) {
      if (!item || typeof item !== 'object') return false;
      const draft = item as Record<string, unknown>;
      if (!isKey(draft) || typeof draft.expected !== 'string' || typeof draft.value !== 'string') return false;
      requested.set(normalizeKey(draft), { key: { section: draft.section, key: draft.key }, expected: draft.expected, value: draft.value });
    }
    if (requested.size !== this.drafts.size) return false;
    for (const [identity, draft] of this.drafts) {
      const submitted = requested.get(identity);
      if (!submitted || submitted.expected !== draft.expected || submitted.value !== draft.value) return false;
    }
    return true;
  }

  private async addFromPicker(): Promise<void> {
    const active = this.activeTarget();
    if (!active) { this.setStatus('Open a local OptiScaler.ini before adding favorites.'); return; }
    const entries = parseIni(active.editor.document.getText());
    const seen = new Set<string>();
    const candidates = entries.filter(entry => {
      const id = normalizeKey(entry);
      if (seen.has(id) || this.favorites.some(favorite => sameIniKey(favorite, entry))) return false;
      seen.add(id); return true;
    });
    const picked = await vscode.window.showQuickPick(candidates.map(item => ({ label: `${item.section || '(global)'}.${item.key}`, description: item.value, item })), { placeHolder: 'Add an INI setting to OptiEditor favorites' });
    if (!picked || vscode.window.activeTextEditor !== active.editor) return;
    await this.addFavorite(picked.item);
  }

  private async addFavorite(key: IniKey): Promise<void> {
    const next = addFavorite(this.favorites, key);
    if (next === this.favorites) { this.status = 'That setting is already a favorite.'; return this.publish(); }
    this.favorites = next; await this.persist(); this.status = `${key.section}.${key.key} added to favorites.`; await this.publish();
  }

  private async persist(): Promise<void> { await this.context.globalState.update(FAVORITES_KEY, this.favorites); }
  private async setStatus(message: string): Promise<void> { this.status = message; this.logFailure(message); await this.publish(); }
  private logFailure(message: string): void { this.output.appendLine(`[${new Date().toISOString()}] ${message}`); }

  private html(webview: vscode.Webview): string {
    const token = nonce();
    const helpers = webview.asWebviewUri(vscode.Uri.joinPath(this.context.extensionUri, 'media', 'webview-helpers.js'));
    const script = webview.asWebviewUri(vscode.Uri.joinPath(this.context.extensionUri, 'media', 'webview.js'));
    const style = webview.asWebviewUri(vscode.Uri.joinPath(this.context.extensionUri, 'media', 'webview.css'));
    return `<!DOCTYPE html><html lang="en"><head><meta charset="UTF-8"><meta name="viewport" content="width=device-width, initial-scale=1.0"><meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src ${webview.cspSource}; style-src ${webview.cspSource}; script-src 'nonce-${token}'"><link rel="stylesheet" href="${style}"><title>OptiEditor Favorites</title></head><body><header><strong>OptiEditor</strong><button id="save" type="button" title="Commit pending values and save">Save</button><button id="actions" type="button" aria-haspopup="menu" aria-expanded="false">Actions</button><div id="menu" role="menu" hidden><button role="menuitem" data-action="add">Add keys…</button><button role="menuitem" data-action="restore">Restore defaults</button></div></header><div id="status" role="status" aria-live="polite"></div><main id="content"><p id="empty">Open a local OptiScaler.ini to edit favorites.</p><div id="groups"></div></main><script nonce="${token}" src="${helpers}"></script><script nonce="${token}" src="${script}"></script></body></html>`;
  }
}

export function activate(context: vscode.ExtensionContext): ExtensionApi | undefined {
  const output = vscode.window.createOutputChannel('OptiEditor');
  const schema = loadSchema(context.extensionPath);
  const provider = new FavoritesProvider(context, schema, output);
  context.subscriptions.push(output, vscode.window.registerWebviewViewProvider('optieditor.favorites', provider, { webviewOptions: { retainContextWhenHidden: true } }));
  context.subscriptions.push(vscode.commands.registerCommand('optieditor.openFavorites', () => provider.open()));
  context.subscriptions.push(vscode.commands.registerCommand('optieditor.addCurrent', () => provider.addCurrent()));
  context.subscriptions.push(vscode.window.onDidChangeActiveTextEditor(() => provider.refresh()));
  context.subscriptions.push(vscode.workspace.onDidChangeTextDocument(event => {
    if (vscode.window.activeTextEditor?.document === event.document) provider.refresh();
  }));
  context.subscriptions.push(vscode.workspace.onDidCloseTextDocument(() => provider.refresh()));
  context.subscriptions.push(vscode.workspace.onDidSaveTextDocument(() => provider.refresh()));
  return context.extensionMode === vscode.ExtensionMode.Test ? { applyValueToEditor, saveDocument } : undefined;
}

export function deactivate(): void { }
