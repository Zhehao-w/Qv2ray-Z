param(
    [Parameter(Mandatory)]
    [ValidatePattern('^14\.\d{2}$')]
    [string]$Toolset
)

$ErrorActionPreference = 'Stop'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$installation = & $vswhere -products '*' -property installationPath |
    Where-Object { Test-Path (Join-Path $_ "VC/Tools/MSVC/$Toolset.*/bin/Hostx64/x64/cl.exe") } |
    Select-Object -First 1
if (-not $installation) { throw "Could not find Visual Studio with MSVC $Toolset for x64." }

$developerCommand = Join-Path $installation 'VC/Auxiliary/Build/vcvarsall.bat'
$environment = & $env:ComSpec /d /c "call `"$developerCommand`" x64 -vcvars_ver=$Toolset && set"
if ($LASTEXITCODE -ne 0 -or $environment -match '^\[ERROR') {
    throw "Visual Studio could not initialize MSVC $Toolset for x64. $($environment -match '^\[ERROR')"
}

foreach ($entry in $environment) {
    if ($entry -notmatch '^([\w()\-]+)=(.*)$') { continue }
    $name = $Matches[1]
    $value = $Matches[2]
    $original = [Environment]::GetEnvironmentVariable($name)
    if ($value -ceq $original) { continue }

    if ($name -ieq 'Path') {
        $originalPaths = $original -split ';'
        $newPaths = @($value -split ';' | Where-Object { $_ -and $_ -notin $originalPaths })
        [array]::Reverse($newPaths)
        $newPaths >> $env:GITHUB_PATH
    } else {
        "$name=$value" >> $env:GITHUB_ENV
    }
}
