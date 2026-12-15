const fs = require('node:fs');
fs.rmSync('out', { recursive: true, force: true });
fs.rmSync('schema', { recursive: true, force: true });
