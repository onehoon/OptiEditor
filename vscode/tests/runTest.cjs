const path = require('node:path');
const { runTests } = require('@vscode/test-electron');

runTests({
  version: '1.106.2',
  extensionDevelopmentPath: path.resolve(__dirname, '..'),
  extensionTestsPath: path.resolve(__dirname, 'suite', 'index.cjs'),
  launchArgs: ['--disable-gpu', path.resolve(__dirname, 'fixtures')],
}).catch(error => { console.error(error); process.exit(1); });
