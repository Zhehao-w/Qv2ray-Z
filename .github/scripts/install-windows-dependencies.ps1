$ErrorActionPreference = 'Stop'
$triplet = 'x64-windows-release'
"QV2RAY_VCPKG_TRIPLET=$triplet" >> $env:GITHUB_ENV

$compiler = (Get-Command cl.exe -CommandType Application).Source.Replace('\', '/')
$grpcBuildTree = Join-Path $PWD 'build/vcpkg/buildtrees/grpc'

# vcpkg redirects Ninja's output to files, even while the compiler is active.
$progress = Start-ThreadJob -StreamingHost $Host -ArgumentList $grpcBuildTree, $triplet -ScriptBlock {
    param($buildTree, $triplet)
    while ($true) {
        Start-Sleep -Seconds 60
        $log = Get-ChildItem -LiteralPath $buildTree -Filter "install-$triplet-rel-out*.log" -File -ErrorAction SilentlyContinue |
            Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1
        if ($null -eq $log) { continue }

        $workers = Get-Process -Name ninja, cl, link, lib, protoc -ErrorAction SilentlyContinue |
            Group-Object ProcessName | ForEach-Object { "$($_.Name)=$($_.Count)" }
        $logAge = [math]::Floor(([datetime]::UtcNow - $log.LastWriteTimeUtc).TotalSeconds)
        Write-Host "gRPC build log last updated ${logAge}s ago. Active tools: $($workers -join ', ')"
        Get-Content -LiteralPath $log.FullName -Tail 3 -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "  $_" }
    }
}

try {
    & ./build/vcpkg/vcpkg.exe install "--triplet=$triplet" "--host-triplet=$triplet" `
        "--overlay-triplets=$PWD/.github/vcpkg-triplets" "--x-install-root=$PWD/build/vcpkg_installed" `
        --disable-metrics 2>&1 | ForEach-Object {
            if ($_ -match '^Compiler found:\s*(.+)$' -and $Matches[1].Trim().Replace('\', '/') -ne $compiler) {
                throw "vcpkg selected '$($Matches[1])', but the build environment uses '$compiler'."
            }
            $_
        } | Tee-Object -FilePath vcpkg-install.log
    $exitCode = $LASTEXITCODE
} finally {
    Remove-Job -Job $progress -Force
}

if ($exitCode -ne 0) {
    $reason = (Get-Content vcpkg-install.log -Tail 20) -join '%0A'
    Write-Host "::error title=Windows Release dependencies::$reason"
    exit $exitCode
}
