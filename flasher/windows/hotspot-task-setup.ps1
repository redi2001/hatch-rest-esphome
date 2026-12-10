<#
.SYNOPSIS
  One-time, elevated: register the on-demand scheduled task "HatchHotspotFlash", which runs hotspot-flash.ps1
  with highest privileges so later runs need no UAC prompt.

.DESCRIPTION
  The task must only ever do what an administrator approved. So it does not run the script in this folder, and
  it does not read its settings from a file the signed-in account can change:

    %ProgramData%\HatchHotspotFlash\hotspot-flash.ps1      a copy of the script, made now
    %ProgramData%\HatchHotspotFlash\hotspot-params.json    the settings given to this script, written now

  That folder is owned by Administrators; SYSTEM and Administrators have full control, Users can read, and
  nothing is inherited. Starting the task repeats exactly this one approved run. To change the settings, or
  after updating hotspot-flash.ps1, run this script again (elevated). Anything else: run hotspot-flash.ps1
  itself, with its one prompt.

  Remove everything with: hotspot-flash.ps1 -Mode remove
  Output: %ProgramData%\HatchHotspotFlash\hotspot-task-setup.log

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File .\hotspot-task-setup.ps1 -Mode run -Minutes 10 -Redirect time.hatchbaby.com,fw-redirector.hatchbaby.com
#>
param(
  [ValidateSet('check', 'run', 'up', 'down')][string]$Mode = 'run',
  [double]$Minutes = 3,
  [string]$HatchAddress = '',
  [string[]]$Block = @(),
  [string[]]$Redirect = @(),
  [ValidateSet('hotspot', 'direct')][string]$Ap = 'hotspot',
  [switch]$NoForward
)
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Source = Join-Path $Root 'hotspot-flash.ps1'
$AdminDir = Join-Path $env:ProgramData 'HatchHotspotFlash'
$Script = Join-Path $AdminDir 'hotspot-flash.ps1'
$Params = Join-Path $AdminDir 'hotspot-params.json'
$TaskName = 'HatchHotspotFlash'

$me = [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not ([Security.Principal.WindowsPrincipal]$me).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
  Write-Host 'Run this from an elevated Windows PowerShell.'
  exit 1
}

# The same rule as Initialize-AdminDir in hotspot-flash.ps1: a folder someone else made first is not trusted.
if (Test-Path -LiteralPath $AdminDir) {
  $owner = (Get-Acl -LiteralPath $AdminDir).GetOwner([Security.Principal.SecurityIdentifier]).Value
  if ($owner -notin 'S-1-5-32-544', 'S-1-5-18') {
    Write-Host "$AdminDir exists and was not made by an administrator (owner $owner). Delete it and run again."
    exit 1
  }
} else {
  New-Item -ItemType Directory -Force $AdminDir | Out-Null
}
& icacls $AdminDir /setowner '*S-1-5-32-544' | Out-Null
& icacls $AdminDir /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' | Out-Null
if ($LASTEXITCODE) { Write-Host "Could not set permissions on $AdminDir"; exit 1 }

Start-Transcript -Path (Join-Path $AdminDir 'hotspot-task-setup.log') | Out-Null
$exit = 0
try {
  $userSid = $me.User.Value
  "Task account: $($me.Name) ($userSid)"

  # -Block a,b arrives as one string through -File; split it. hotspot-flash.ps1 checks every value again.
  $Block = @($Block | ForEach-Object { $_ -split '[,\s]+' } | Where-Object { $_ })
  $Redirect = @($Redirect | ForEach-Object { $_ -split '[,\s]+' } | Where-Object { $_ })

  Copy-Item -LiteralPath $Source -Destination $Script -Force
  [ordered]@{ mode = $Mode; minutes = $Minutes; hatchAddress = $HatchAddress; block = $Block; redirect = $Redirect
    ap = $Ap; noForward = [bool]$NoForward } | ConvertTo-Json | Set-Content -LiteralPath $Params -Encoding UTF8
  # Files replaced in place keep their old permissions: put the folder's own back on both.
  foreach ($file in $Script, $Params) { & icacls $file /reset | Out-Null }

  $action = New-ScheduledTaskAction -Execute "$env:windir\System32\WindowsPowerShell\v1.0\powershell.exe" `
    -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Minimized -File `"$Script`" -FromTask" -WorkingDirectory $AdminDir
  $principal = New-ScheduledTaskPrincipal -UserId $userSid -LogonType Interactive -RunLevel Highest
  $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -ExecutionTimeLimit (New-TimeSpan -Minutes 40) -MultipleInstances IgnoreNew
  Register-ScheduledTask -TaskName $TaskName -Action $action -Principal $principal -Settings $settings `
    -Description 'Hatch install: the copy of hotspot-flash.ps1 and its settings in ProgramData\HatchHotspotFlash. On demand only; remove when done.' `
    -Force | Out-Null

  $task = Get-ScheduledTask -TaskName $TaskName
  "Task: $($task.TaskName), triggers: $(@($task.Triggers).Count), run level: $($task.Principal.RunLevel), logon: $($task.Principal.LogonType), user: $($task.Principal.UserId)"
  "Action: $($task.Actions[0].Execute) $($task.Actions[0].Arguments)"
  "Settings: $(Get-Content -LiteralPath $Params -Raw)"
  '--- permissions'
  foreach ($path in $AdminDir, $Script, $Params) { & icacls $path | Out-Host }
  "Start it with: schtasks /run /tn $TaskName"
} catch {
  "ERROR: $($_.Exception.Message)"
  $exit = 1
} finally {
  Stop-Transcript | Out-Null
}
exit $exit
