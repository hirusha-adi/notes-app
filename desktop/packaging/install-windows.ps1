# Invoked by notes.cmd after a successful Release build. Only touch the
# current user's application directory, Environment key and Start menu.
$ErrorActionPreference = "Stop"

function Add-VesperUserPath([string]$bin) {
    $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey("Environment")
    try {
        # Reading via Environment.GetEnvironmentVariable expands %VAR% entries.
        # Keep the user's original strings and registry value type intact.
        $raw = $key.GetValue("Path", $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        $kind = [Microsoft.Win32.RegistryValueKind]::ExpandString
        if ($null -ne $raw) {
            $kind = $key.GetValueKind("Path")
            if ($kind -notin "String", "ExpandString") { throw "Unsupported user Path registry value type." }
        }
        if ($raw) {
            foreach ($entry in ($raw -split ";")) {
                $path = $entry.Trim().Trim('"')
                if ($kind -eq "ExpandString") { $path = [Environment]::ExpandEnvironmentVariables($path) }
                if ($path.Replace("\", "/").TrimEnd("/") -eq $bin.Replace("\", "/")) { return }
            }
        }
        $updated = if ($raw) { "$bin;$raw" } else { $bin }
        $key.SetValue("Path", $updated, $kind)
    } finally {
        $key.Dispose()
    }

    # Notify Explorer so programs started from it inherit the new PATH.
    try {
        Add-Type -Namespace Vesper -Name EnvironmentChange -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("user32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
public static extern System.IntPtr SendMessageTimeout(System.IntPtr hwnd, uint msg, System.IntPtr wParam,
    string lParam, uint flags, uint timeout, out System.IntPtr result);
'@
        $result = [IntPtr]::Zero
        [void][Vesper.EnvironmentChange]::SendMessageTimeout(
            [IntPtr]0xffff, 0x001a, [IntPtr]::Zero, "Environment", 2, 2000, [ref]$result)
    } catch {
        Write-Warning "Could not notify Explorer. Sign out and back in to refresh PATH."
    }
}

function Add-VesperShortcut([string]$exe) {
    try {
        $programs = [Environment]::GetFolderPath("Programs")
        if (!$programs) { return }
        $file = Join-Path $programs "Vesper.lnk"
        $shell = New-Object -ComObject WScript.Shell
        $link = $shell.CreateShortcut($file)
        if ([IO.File]::Exists($file) -and $link.TargetPath -ne $exe) {
            Write-Warning "Leaving the existing Start menu shortcut alone."
            return
        }
        $link.TargetPath = $exe
        $link.WorkingDirectory = [IO.Path]::GetDirectoryName($exe)
        $link.Save()
    } catch {
        Write-Warning "Could not add the Start menu shortcut. Use notes-app to launch Vesper."
    }
}

function Register-VesperTerminal([string]$exe) {
    $protocol = $null
    $command = $null
    try {
        $protocol = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey("Software\Classes\vesper-notes")
        $command = $protocol.CreateSubKey("shell\open\command")
        $target = '"' + $exe + '" --terminal-uri "%1"'
        $existing = $command.GetValue("")
        if ($existing -and $existing -ne $target) {
            Write-Warning "Leaving the existing vesper-notes protocol handler alone."
            return
        }
        $command.SetValue("", $target)
        $protocol.SetValue("", "URL:Vesper local terminal")
        $protocol.SetValue("URL Protocol", "")
    } catch {
        Write-Warning "Could not register the vesper-notes protocol handler."
    } finally {
        if ($command) { $command.Dispose() }
        if ($protocol) { $protocol.Dispose() }
    }
}

if (!$env:LOCALAPPDATA) { throw "The current user's LOCALAPPDATA directory is unavailable." }
$source = Split-Path -Parent $PSScriptRoot
$destination = Join-Path (Join-Path $env:LOCALAPPDATA "Programs") "Vesper"
$bin = Join-Path $destination "bin"
$commands = Join-Path $bin "packaging"
$marker = Join-Path $commands "vesper-source.txt"
$exe = Join-Path $bin "notes-app.exe"

if (Test-Path -LiteralPath $destination) {
    $attributes = [IO.File]::GetAttributes($destination)
    if (($attributes -band [IO.FileAttributes]::ReparsePoint) -or ![IO.File]::Exists($marker)) {
        throw "Refusing to overwrite an unrelated installation at '$destination'."
    }
} else {
    [void][IO.Directory]::CreateDirectory($commands)
    # An interrupted first deployment can be retried in this directory.
    [IO.File]::WriteAllText($marker, $source)
}

# Let Qt's CMake deployment script supply matching DLLs and plugins.
& cmake --install "$source/build/windows/Release" --config Release --prefix $destination
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if (![IO.File]::Exists($exe)) { throw "The install did not produce '$exe'." }

# The installed command may itself be running this upgrade. Leave matching
# dispatchers alone instead of replacing a batch file while cmd.exe reads it.
function Install-VesperCommand([string]$from, [string]$to) {
    if (![IO.File]::Exists($to) -or [IO.File]::ReadAllText($from) -cne [IO.File]::ReadAllText($to)) {
        [IO.File]::Copy($from, $to, $true)
    }
}
Install-VesperCommand (Join-Path $source "notes.cmd") (Join-Path $bin "notes.cmd")
Install-VesperCommand (Join-Path $PSScriptRoot "notes.ps1") (Join-Path $commands "notes.ps1")
[IO.File]::WriteAllText($marker, $source)
Add-VesperUserPath $bin
Add-VesperShortcut $exe
Register-VesperTerminal $exe
Write-Output "Installed $exe"
Write-Output "Open a new terminal to run notes-app or notes from any directory."
