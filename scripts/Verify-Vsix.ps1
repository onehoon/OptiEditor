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
  $reader = [System.IO.StreamReader]::new($schemaEntry.Open())
  try { $schema = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
  if ($schema.schemaId -ne 'optiscaler.v10.master' -or $schema.settingCount -ne 357 -or $schema.settings.Count -ne 357) {
    throw 'VSIX schema identity or setting count is incorrect.'
  }
  Write-Host "Verified VSIX contents: $resolved"
} finally { $archive.Dispose() }
