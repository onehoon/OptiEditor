const fs = require('node:fs');
const path = require('node:path');
const source = path.resolve(__dirname, '../../schema/optiscaler-v10-master.json');
const licenseSource = path.resolve(__dirname, '../../LICENSE');
const targetDir = path.resolve(__dirname, '../schema');
const target = path.join(targetDir, 'optiscaler-v10-master.json');
const schema = JSON.parse(fs.readFileSync(source, 'utf8'));
if (schema.schemaId !== 'optiscaler.v10.master' || !Array.isArray(schema.settings) || !Number.isInteger(schema.settingCount) || schema.settingCount !== schema.settings.length) {
  throw new Error('The checked-in OptiScaler V10 schema has an unexpected identity or inconsistent setting count.');
}
fs.mkdirSync(targetDir, { recursive: true });
fs.copyFileSync(source, target);
fs.copyFileSync(licenseSource, path.resolve(__dirname, '../LICENSE'));
