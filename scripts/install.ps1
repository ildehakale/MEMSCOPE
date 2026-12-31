# memscope setup (Windows 10/11)
#   install.cmd              install
#   install.cmd -Deps        also install missing build tools (winget)
#   install.cmd -Uninstall   uninstall
param(
    [string]$Prefix = (Join-Path $env:LOCALAPPDATA 'Programs\memscope'),
    [switch]$Deps,
    [switch]$Uninstall
)
$ErrorActionPreference = 'Stop'
$source = Split-Path $PSScriptRoot -Parent
$bin = Join-Path $Prefix 'bin'

function Has($name) { [bool](Get-Command $name -ErrorAction SilentlyContinue) }

# Updates the user PATH without expanding its %VARIABLES%.
function Set-UserPath([bool]$add) {
    $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey('Environment')
    $raw = [string]$key.GetValue('Path', '', 'DoNotExpandEnvironmentNames')
    $kept = @($raw -split ';' | Where-Object { $_ -and $_.TrimEnd('\') -ne $bin })
    if ($add) { $kept += $bin }
    $new = $kept -join ';'
    if ($new -ne $raw) {
        $key.SetValue('Path', $new, 'ExpandString')
        # Announces the change to running programs.
        [Environment]::SetEnvironmentVariable('MEMSCOPE_SETUP', $null, 'User')
    }
    $key.Close()
}

function Update-SessionPath {
    $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
                [Environment]::GetEnvironmentVariable('Path', 'User') + ';' + $env:Path
}

function Has-Msvc {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) { return $false }
    [bool](& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)
}
function Has-MinGw { (Has 'g++') -and (Has 'mingw32-make') }

function Invoke-Checked([string]$program, [string[]]$arguments) {
    & $program @arguments | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "$program failed (code $LASTEXITCODE)" }
}

function Install-Memscope {
    if ($Deps) {
        if (-not (Has 'winget')) { throw 'winget not found; install CMake and Visual Studio Build Tools' }
        $common = @('--exact', '--accept-source-agreements', '--accept-package-agreements')
        if (-not (Has 'cmake')) { Invoke-Checked 'winget' (@('install', '--id', 'Kitware.CMake') + $common) }
        if (-not (Has-Msvc) -and -not (Has-MinGw)) {
            Write-Host 'Installing Visual Studio Build Tools (several GB)...'
            Invoke-Checked 'winget' (@('install', '--id', 'Microsoft.VisualStudio.2022.BuildTools') + $common + @(
                '--override', '--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'))
        }
        Update-SessionPath
    }

    $msvc = Has-Msvc
    if (-not (Has 'cmake') -or (-not $msvc -and -not (Has-MinGw))) {
        throw 'CMake and a C++ compiler (Visual Studio or MinGW) are required. To install them: scripts\install.cmd -Deps'
    }

    $build = Join-Path ([IO.Path]::GetTempPath()) ('memscope-' + [guid]::NewGuid().ToString('N'))
    try {
        $configure = @('-S', $source, '-B', $build, '-DCMAKE_BUILD_TYPE=Release', '-DMEMSCOPE_BUILD_TESTS=OFF')
        # Pick a generator only for MinGW; otherwise CMake finds Visual Studio.
        if (-not $msvc) { $configure += @('-G', 'MinGW Makefiles', '-DCMAKE_CXX_COMPILER=g++') }
        Write-Host 'Building memscope...'
        Invoke-Checked 'cmake' $configure
        Invoke-Checked 'cmake' @('--build', $build, '--config', 'Release', '--parallel')
        Invoke-Checked 'cmake' @('--install', $build, '--config', 'Release', '--prefix', $Prefix)
    } finally {
        if (Test-Path $build) { Remove-Item $build -Recurse -Force -ErrorAction SilentlyContinue }
    }
    Invoke-Checked (Join-Path $bin 'memscope.exe') @('--version')
    Set-UserPath $true
    Write-Host "Installed: $bin"
    Write-Host 'Open a new terminal and try: memscope scan .'
}

try {
    if ($Uninstall) {
        foreach ($file in 'bin\memscope.exe', 'lib\memscope_agent.lib', 'lib\libmemscope_agent.a',
                          'share\memscope\LICENSE', 'share\memscope\README.md') {
            $path = Join-Path $Prefix $file
            if (Test-Path $path) { Remove-Item $path -Force }
        }
        Set-UserPath $false
        Write-Host 'memscope removed.'
    } else {
        Install-Memscope
    }
} catch {
    Write-Host "error: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
