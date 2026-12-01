param(
    [Parameter(Mandatory)]
    [string]$Deployment
)

$ErrorActionPreference = 'Stop'
$deploymentPath = (Resolve-Path $Deployment).Path
$app = Join-Path $deploymentPath 'Qv2ray-Z.exe'
& windeployqt --release --compiler-runtime --no-translations --verbose 2 --dir $deploymentPath $app
if ($LASTEXITCODE -ne 0) { throw 'windeployqt failed.' }

foreach ($check in @(
    @{ Directory = 'plugins'; Pattern = 'QvPlugin-*.dll' },
    @{ Directory = 'lang'; Pattern = '*.qm' }
)) {
    $directory = Join-Path $deploymentPath $check.Directory
    if ((Test-Path $directory) -and (Get-ChildItem $directory -File -Filter $check.Pattern)) {
        throw "Deployment unexpectedly contains retired files matching $($check.Directory)/$($check.Pattern)."
    }
}
if (Test-Path (Join-Path $deploymentPath 'translations')) {
    throw 'Deployment unexpectedly contains Qt translation bundles.'
}

$env:XRAY_LOCATION_ASSET = $env:GEO_DIR
foreach ($fixture in @(
    'vless-tls-vision.json',
    'vless-reality-vision.json',
    'geo-routing-full.json',
    'geo-routing-cn-private-ext.json',
    'hysteria2-client.json'
)) {
    Write-Host "Validating $fixture with $env:XRAY_VERSION"
    & $env:XRAY_BIN run -test -c ".github/xray-fixtures/$fixture"
    if ($LASTEXITCODE -ne 0) { throw "Xray rejected $fixture." }
}

$xray = Join-Path $deploymentPath 'xray.exe'
Copy-Item $env:XRAY_BIN -Destination $xray -Force
$sourceVersion = (Get-Content 'makespec/VERSION' -Raw).Trim()
$metadata = [ordered]@{
    schema_version = 2
    qv2ray_version = $sourceVersion
    qv2ray_commit = $env:GITHUB_SHA
    xray_version = $env:XRAY_VERSION
    xray_asset = $env:XRAY_ASSET
    xray_sha256 = $env:XRAY_SHA256
    geo_rules_source = $env:GEO_RULES_SOURCE
    geo_rules_version = $env:GEO_RULES_VERSION
    geoip_asset = $env:GEOIP_ASSET
    geosite_asset = $env:GEOSITE_ASSET
    geo_cn_private_source = $env:GEO_CN_PRIVATE_SOURCE
    geo_cn_private_version = $env:GEO_CN_PRIVATE_VERSION
    geoip_cn_private_asset = $env:GEOIP_CN_PRIVATE_ASSET
    qt_version = '5.15.2'
    msvc_toolset = '14.2'
    runner_image = 'windows-2022'
    component_model = 'in-process'
}
$assets = @(
    @{ File = 'geoip.dat'; Key = 'geoip_sha256'; SHA256 = $env:GEOIP_SHA256 },
    @{ File = 'geosite.dat'; Key = 'geosite_sha256'; SHA256 = $env:GEOSITE_SHA256 },
    @{ File = 'geoip-only-cn-private.dat'; Key = 'geoip_cn_private_sha256'; SHA256 = $env:GEOIP_CN_PRIVATE_SHA256 }
)
foreach ($asset in $assets) {
    $destination = Join-Path $deploymentPath $asset.File
    Copy-Item (Join-Path $env:GEO_DIR $asset.File) -Destination $destination -Force
    $hash = (Get-FileHash $destination -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($hash -ne $asset.SHA256) {
        throw "Packaged $($asset.File) does not match the dependency pin."
    }
    $metadata[$asset.Key] = $hash
}
if ((Get-FileHash $xray -Algorithm SHA256).Hash -ne (Get-FileHash $env:XRAY_BIN -Algorithm SHA256).Hash) {
    throw 'Packaged xray.exe does not match the verified archive binary.'
}

$xrayVersionOutput = & $xray version 2>&1 | Out-String
$expectedXray = $env:XRAY_VERSION -replace '^v', ''
if ($LASTEXITCODE -ne 0 -or $xrayVersionOutput -notmatch [regex]::Escape($expectedXray)) {
    throw "Packaged xray.exe did not report pinned version $env:XRAY_VERSION."
}
Write-Host $xrayVersionOutput

$appVersionOutput = & $app --version 2>&1 | Out-String
if ($LASTEXITCODE -ne 0 -or $appVersionOutput -notmatch [regex]::Escape($sourceVersion)) {
    throw "Packaged Qv2ray-Z.exe did not report source version $sourceVersion."
}
Write-Host $appVersionOutput

$manifestPath = Join-Path $deploymentPath 'release-manifest.json'
$metadata | ConvertTo-Json | Set-Content $manifestPath -Encoding utf8
$manifest = Get-Content $manifestPath -Raw | ConvertFrom-Json -AsHashtable
foreach ($field in $metadata.Keys) {
    if ($manifest[$field] -ne $metadata[$field]) {
        throw "Packaged release manifest has an unexpected value for $field."
    }
}
