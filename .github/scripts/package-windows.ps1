param(
    [Parameter(Mandatory)]
    [string]$Deployment,
    [Parameter(Mandatory)]
    [string]$VcpkgInstalled,
    [Parameter(Mandatory)]
    [string]$VcpkgTriplet
)

$ErrorActionPreference = 'Stop'
$deploymentPath = (Resolve-Path $Deployment).Path
$app = Join-Path $deploymentPath 'Qv2ray-Z.exe'
$windowsPins = (Get-Content '.github/release-dependencies.json' -Raw | ConvertFrom-Json).windows_toolchain
$vcpkgPin = (Get-Content 'vcpkg.json' -Raw | ConvertFrom-Json).'builtin-baseline'

foreach ($runtime in @('Qt6Core.dll', 'libssl-3-x64.dll', 'libcrypto-3-x64.dll')) {
    if (-not (Test-Path (Join-Path $deploymentPath $runtime) -PathType Leaf)) {
        throw "Missing runtime: $runtime"
    }
}
foreach ($plugin in @('qwindows.dll', 'qopensslbackend.dll')) {
    if (-not (Get-ChildItem $deploymentPath -Recurse -File -Filter $plugin)) {
        throw "Missing Qt platform or TLS plugin: $plugin"
    }
}
if (Get-ChildItem $deploymentPath -Recurse -File |
    Where-Object Name -Match '^(Qt5.*|libssl-1_1.*|libcrypto-1_1.*)\.dll$') {
    throw 'Deployment contains legacy Qt 5 or OpenSSL 1.1 DLLs.'
}
$qtInfo = (Get-Item (Join-Path $deploymentPath 'Qt6Core.dll')).VersionInfo
$qtVersion = "$($qtInfo.ProductMajorPart).$($qtInfo.ProductMinorPart).$($qtInfo.ProductBuildPart)"
if ($qtVersion -ne $windowsPins.qt_version) {
    throw "Packaged Qt version $qtVersion does not match $($windowsPins.qt_version)."
}
if ($env:VCToolsVersion -notmatch "^$([regex]::Escape($windowsPins.msvc_toolset))\.") {
    throw "Unexpected MSVC toolset version: $env:VCToolsVersion"
}

$dependencyVersions = [ordered]@{}
$architecturePattern = "(?m)^Architecture: $([regex]::Escape($VcpkgTriplet))\s*$"
foreach ($package in ((Get-Content (Join-Path $VcpkgInstalled 'vcpkg/status') -Raw) -split '\r?\n\r?\n')) {
    if ($package -notmatch $architecturePattern -or $package -match '(?m)^Feature:') { continue }
    if ($package -match '(?m)^Package: (curl|grpc|libuv|openssl|protobuf)\s*$') {
        $name = $Matches[1]
        if ($package -match '(?m)^Version: ([^\r\n]+)') {
            $dependencyVersions[$name] = $Matches[1]
        }
    }
}
foreach ($name in @('curl', 'grpc', 'libuv', 'openssl', 'protobuf')) {
    if (-not $dependencyVersions[$name]) { throw "Missing installed vcpkg dependency version: $name" }
}
$opensslPin = (Get-Content '.github/vcpkg-ports/openssl/vcpkg.json' -Raw | ConvertFrom-Json).version
if ($dependencyVersions.openssl -ne $opensslPin) {
    throw "Expected OpenSSL $opensslPin, installed $($dependencyVersions.openssl)."
}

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
    schema_version = 3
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
    qt_version = $qtVersion
    msvc_toolset = $env:VCToolsVersion
    runner_image = $env:ImageOS
    runner_image_version = $env:ImageVersion
    vcpkg_baseline = $vcpkgPin
    vcpkg_triplet = $VcpkgTriplet
    windows_dependencies = $dependencyVersions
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

# The package must load its own Qt plugins, OpenSSL, and transitive DLLs.
$smokeDirectory = New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP ("qv2ray-smoke-" + [guid]::NewGuid()))
try {
    $start = [System.Diagnostics.ProcessStartInfo]::new($app, '--version')
    $start.UseShellExecute = $false
    $start.WorkingDirectory = $smokeDirectory.FullName
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $start.Environment['PATH'] = "$env:SystemRoot\System32;$env:SystemRoot"
    $start.Environment['QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES'] = '1'
    foreach ($name in @('QT_PLUGIN_PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH', 'OPENSSL_CONF', 'OPENSSL_MODULES')) {
        [void]$start.Environment.Remove($name)
    }
    $process = [System.Diagnostics.Process]::Start($start)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit(30000)) {
            $process.Kill($true)
            throw 'The packaged application did not complete its startup check.'
        }

        $appVersionOutput = $stdout.GetAwaiter().GetResult() + $stderr.GetAwaiter().GetResult()
        Write-Host $appVersionOutput
        if ($process.ExitCode -ne 0 -or $appVersionOutput -notmatch [regex]::Escape($sourceVersion)) {
            throw "Packaged Qv2ray-Z.exe did not report source version $sourceVersion."
        }
        $opensslVersion = ($dependencyVersions.openssl -split '#')[0]
        if ($appVersionOutput -notmatch "Qt TLS runtime: openssl / OpenSSL $([regex]::Escape($opensslVersion))\b") {
            throw "Packaged Qt Network did not load OpenSSL $opensslVersion."
        }
    } finally {
        $process.Dispose()
    }
} finally {
    Remove-Item $smokeDirectory.FullName -Recurse -Force
}

$manifestPath = Join-Path $deploymentPath 'release-manifest.json'
$metadata | ConvertTo-Json -Depth 5 | Set-Content $manifestPath -Encoding utf8
$manifest = Get-Content $manifestPath -Raw | ConvertFrom-Json -AsHashtable
foreach ($field in $metadata.Keys) {
    if (($manifest[$field] | ConvertTo-Json -Depth 5 -Compress) -ne ($metadata[$field] | ConvertTo-Json -Depth 5 -Compress)) {
        throw "Packaged release manifest has an unexpected value for $field."
    }
}
