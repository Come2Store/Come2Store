# Turns starting the Come2Store server with Windows on or off (a shortcut in the Startup folder).
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$bat = Join-Path $here 'start.bat'
$link = Join-Path ([Environment]::GetFolderPath('Startup')) 'Come2Store.lnk'
$older = Join-Path ([Environment]::GetFolderPath('Startup')) 'Come2PS4.lnk'
try {
    if (-not (Test-Path -LiteralPath $bat) ) { throw 'start.bat not found. Run AUTOSTART.bat from the main folder.' }
    # up to version 1.25 the shortcut was called Come2PS4
    if (Test-Path -LiteralPath $older) { Move-Item -LiteralPath $older -Destination $link -Force }
    # a shortcut to another folder (an old installation) is replaced without asking
    $old = if (Test-Path -LiteralPath $link) { (New-Object -ComObject WScript.Shell).CreateShortcut($link).TargetPath }
    if ($old -and $old -eq $bat) {
        $a = Read-Host 'Come2Store starts with Windows. Type D to disable it, or press Enter to keep it'
        if ($a -eq 'd') { Remove-Item -LiteralPath $link; Write-Host 'Disabled.' -ForegroundColor Green } else { Write-Host 'Still enabled.' }
    } else {
        $s = (New-Object -ComObject WScript.Shell).CreateShortcut($link)
        $s.TargetPath = $bat
        $s.Arguments = '--no-browser'
        $s.WorkingDirectory = $here
        $s.WindowStyle = 7
        $s.Save()
        Write-Host 'Done. The server will now start with Windows, minimised to the taskbar.' -ForegroundColor Green
        Write-Host 'To undo this, run this file again.'
    }
} catch { Write-Host "Failed: $($_.Exception.Message)" -ForegroundColor Yellow }
