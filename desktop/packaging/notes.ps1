# This dispatcher is also installed alongside notes-app.exe.
$ErrorActionPreference = "Stop"
$usage = @"
Usage: notes build | install | help

  build    Compile an optimized notes-app.exe in the source checkout.
  install  Build and install Vesper and both commands for this user.
  help     Show this message (-h or --help).

Launch with notes-app [workspace or Markdown file].
"@

if ($args.Count -eq 0 -or ($args.Count -eq 1 -and $args[0] -in "help", "-h", "--help")) {
    Write-Output $usage
    exit 0
}
if ($args.Count -ne 1 -or $args[0] -notin "build", "install") {
    [Console]::Error.WriteLine($usage)
    exit 2
}

# Store the checkout as data instead of interpolating it into a batch script.
$marker = Join-Path $PSScriptRoot "vesper-source.txt"
$checkout = Split-Path -Parent $PSScriptRoot
if ([IO.File]::Exists($marker)) {
    $checkout = [IO.File]::ReadAllText($marker)
}
$script = Join-Path $checkout "run.ps1"
if (![IO.File]::Exists($script)) {
    throw "Source checkout missing at '$checkout'. Run .\notes.cmd install in the current checkout."
}
& $script --release --build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($args[0] -eq "install") {
    & (Join-Path $checkout "packaging/install-windows.ps1")
    exit $LASTEXITCODE
}
