param([Parameter(Mandatory = $true)][string]$VsixPath)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$resolved = (Resolve-Path -LiteralPath $VsixPath).Path
$archive = [System.IO.Compression.ZipFile]::OpenRead($resolved)
try {
  $names = @($archive.Entries | ForEach-Object { $_.FullName })
  $required = @(
    'extension/package.json',
    'extension/out/extension.js',
    'extension/media/webview-helpers.js',
    'extension/media/webview.js',
    'extension/media/webview.css',
    'extension/schema/optiscaler-v10-master.json',
    'extension/readme.md',
    'extension/LICENSE.txt'
  )
  foreach ($entry in $required) {
    if ($entry -notin $names) { throw "VSIX is missing required entry: $entry" }
  }
  if ($names | Where-Object { $_ -match '^extension/(tests|src|node_modules)/' }) {
    throw 'VSIX contains excluded test, source, or dependency files.'
  }
  $schemaEntry = $archive.GetEntry('extension/schema/optiscaler-v10-master.json')
  $sourceSchema = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\schema\optiscaler-v10-master.json')).Path
  $sourceBytes = [System.IO.File]::ReadAllBytes($sourceSchema)
  $stream = $schemaEntry.Open()
  $buffer = [System.IO.MemoryStream]::new()
  try { $stream.CopyTo($buffer); $packagedBytes = $buffer.ToArray() } finally { $stream.Dispose(); $buffer.Dispose() }
  $sha = [System.Security.Cryptography.SHA256]::Create()
  try {
    $sourceHash = [Convert]::ToHexString($sha.ComputeHash($sourceBytes))
    $packagedHash = [Convert]::ToHexString($sha.ComputeHash($packagedBytes))
  } finally { $sha.Dispose() }
  if ($sourceHash -ne $packagedHash) { throw 'The VSIX schema differs from the checked-in V10 catalog.' }
  $schema = [System.Text.Encoding]::UTF8.GetString($packagedBytes) | ConvertFrom-Json
  if ($schema.schemaId -ne 'optiscaler.v10.master' -or $schema.settingCount -ne $schema.settings.Count) {
    throw 'VSIX schema identity or declared setting count is incorrect.'
  }
  Write-Host "Verified VSIX contents: $resolved"
} finally { $archive.Dispose() }
