# Compatible with Windows PowerShell 5.1 and PowerShell 7.
$ErrorActionPreference = "Stop"
$config = "Release"
$tests = "OFF"
$package = $false
$launch = $true
$forward = $false
$appArgs = @()
foreach ($argument in $args) {
    if ($forward) {
        $appArgs += $argument
        continue
    }
    switch ($argument) {
        "--debug"   { $config = "Debug" }
        "--release" { $config = "Release" }
        "--build"   { $launch = $false }
        "--test"    { $tests = "ON"; $launch = $false }
        "--package" { $package = $true; $launch = $false }
        "--"        { $forward = $true }
        { $_ -in "--help", "-h" } {
            Write-Output "Usage: .\run.cmd [--debug|--release] [--build] [--test] [--package] [--] [workspace]"
            Write-Output "Build and launch Vesper in Release mode. Build, test or package flags skip launch."
            exit 0
        }
        default {
            if ($argument -like "-*") { throw "Unrecognized option $argument. Use --help for usage." }
            $forward = $true
            $appArgs += $argument
        }
    }
}

function Invoke-BuildStep([string]$program) {
    & $program @args
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$build = Join-Path $PSScriptRoot "build/windows/$config"
$configure = @("-S", $PSScriptRoot, "-B", $build, "-DCMAKE_BUILD_TYPE=$config", "-DBUILD_TESTING=$tests")
if (!$env:CMAKE_GENERATOR) { $configure += @("-A", "x64") }
if (!$env:Qt6_ROOT -and !$env:Qt6_DIR -and !$env:CMAKE_PREFIX_PATH) {
    $qtRoot = $env:QTDIR
    if (!$qtRoot) {
        # The default Qt Online Installer layouts for the x64 MSVC kit.
        $kits = @("$env:SystemDrive\Qt\6.*\msvc*_64", "$HOME\Qt\6.*\msvc*_64")
        $kit = Get-ChildItem -Path $kits -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Parent.Name -match '^6\.\d+\.\d+$' } |
            Sort-Object { [version]$_.Parent.Name } -Descending | Select-Object -First 1
        if ($kit) { $qtRoot = $kit.FullName }
    }
    if ($qtRoot) { $configure += "-DQt6_ROOT=$qtRoot" }
}
$jobs = $env:CMAKE_BUILD_PARALLEL_LEVEL
if (!$jobs) { $jobs = 4 }

$originalPath = $env:PATH
try {
    Invoke-BuildStep cmake @configure
    # Make the configured kit's DLLs visible to CTest and the development build.
    $entry = Select-String -LiteralPath "$build/CMakeCache.txt" -Pattern '^Qt6_DIR:[^=]+=(.+)$'
    if ($entry) {
        $qtBin = Join-Path $entry.Matches[0].Groups[1].Value "../../../bin"
        $env:PATH = "$qtBin;$env:PATH"
    }
    Invoke-BuildStep cmake --build $build --config $config --parallel $jobs
    if ($tests -eq "ON") {
        Invoke-BuildStep ctest --test-dir $build -C $config --output-on-failure --no-tests=error
    }
    if ($package) {
        Invoke-BuildStep cmake --install $build --config $config --prefix "$PSScriptRoot/dist/windows-$config"
    }
    if ($launch) {
        $binary = "$build/$config/notes-app.exe"
        if (!(Test-Path -LiteralPath $binary)) { $binary = "$build/notes-app.exe" }
        Invoke-BuildStep $binary @appArgs
    }
} finally {
    $env:PATH = $originalPath
}
