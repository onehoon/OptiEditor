const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const os = require('node:os');
const path = require('node:path');
const vscode = require('vscode');

module.exports = async function runSmokeTest() {
  let folder;
  try {
    folder = await fs.mkdtemp(path.join(os.tmpdir(), 'optieditor-vscode-'));
    const iniPath = path.join(folder, 'OptiScaler.ini');
    const otherPath = path.join(folder, 'Other.ini');
    await fs.writeFile(iniPath, '[FrameGen]\r\nEnabled = auto ; keep\r\nUnknown=α=β\r\n');
    await fs.writeFile(otherPath, '[FrameGen]\nEnabled=auto\n');
    const extension = vscode.extensions.getExtension('onehoon.optieditor');
    assert.ok(extension);
    const api = await extension.activate();
    const document = await vscode.workspace.openTextDocument(vscode.Uri.file(iniPath));
    const editor = await vscode.window.showTextDocument(document);
    await vscode.commands.executeCommand('optieditor.openFavorites');
    const result = await api.applyValueToEditor(editor, { section: 'FrameGen', key: 'Enabled' }, 'auto', 'true');
    assert.equal(result.ok, true);
    assert.equal(document.isDirty, true);
    assert.equal(document.getText(), '[FrameGen]\r\nEnabled = true ; keep\r\nUnknown=α=β\r\n');

    await vscode.window.showTextDocument(document);
    await vscode.commands.executeCommand('undo');
    assert.match(document.getText(), /Enabled = auto ; keep/);
    await vscode.commands.executeCommand('redo');
    assert.match(document.getText(), /Enabled = true ; keep/);
    assert.equal((await api.saveDocument(document)).ok, true);
    assert.equal((await fs.readFile(iniPath, 'utf8')).includes('Enabled = true ; keep'), true);

    const other = await vscode.workspace.openTextDocument(vscode.Uri.file(otherPath));
    await vscode.window.showTextDocument(other);
    assert.equal(other.getText(), '[FrameGen]\nEnabled=auto\n');
    assert.equal((await fs.readFile(otherPath, 'utf8')), '[FrameGen]\nEnabled=auto\n');
    const stale = await api.applyValueToEditor(editor, { section: 'FrameGen', key: 'Enabled' }, 'auto', 'false');
    assert.equal(stale.ok, false);
    assert.match(other.getText(), /Enabled=auto/);
    console.log('OptiEditor extension-host smoke checks passed.');
  } finally {
    await vscode.commands.executeCommand('workbench.action.closeAllEditors');
    if (folder) await fs.rm(folder, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 });
  }
};
