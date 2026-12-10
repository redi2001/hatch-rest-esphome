<#
.SYNOPSIS
  Make this PC's Mobile Hotspot the only network of one stock Hatch during an install test. One UAC prompt.

.DESCRIPTION
  Modes:
    check  Read-only, no admin: Wi-Fi radio, hotspot capability and band, pktmon, flasher. Changes nothing.
    run    (default) up; then, if -HatchAddress is given, the running flasher gives that Hatch the hotspot's
           Wi-Fi name and passphrase (wifi_scan, then wifi_configure); waits -Minutes (or until Enter is
           pressed); then down. down always runs, also after an error or Ctrl+C.
    up     up only, recorded in a state file. If up fails part-way, it runs down itself.
    down   Undo what the state file says up did. Safe to run more than once.

  up:   Wi-Fi radio on; hotspot band 2.4 GHz; Mobile Hotspot on (shares Ethernet); inbound allow TCP 8000
        to the hotspot address from the hotspot subnet only; optional hosts-file blocks (-Block, mapped to
        0.0.0.0); pktmon capture of the hotspot subnet. Prints the hotspot's SSID and gateway address.
        The passphrase is never printed or written anywhere: it goes from Windows straight into the
        flasher's wifi_configure request.
  down: pktmon stopped and converted to .pcapng in captures\ (next to this script); firewall rule removed;
        this script's own hosts lines removed; hotspot off; band and Wi-Fi radio put back as they were before up.

  Output is also written to captures\hotspot-<time>.log.
  What an elevated run reads back later (the state file, and the scheduled task's parameters) is kept in
  %ProgramData%\HatchHotspotFlash, which only administrators can write.
  A pktmon capture or filter that is already there is left alone: this run then records nothing.
  The flasher must already be running (unelevated), e.g. with --advertise 192.168.137.1.

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File .\hotspot-flash.ps1 -Mode check
.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File .\hotspot-flash.ps1 -Mode run -Minutes 3 -HatchAddress 24:DC:C3:00:00:00
.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File .\hotspot-flash.ps1 -Mode run -Block a.example.com,b.example.com
#>
param(
  [ValidateSet('check', 'run', 'up', 'down', 'remove')][string]$Mode = 'run',
  [double]$Minutes = 3,
  [string]$HatchAddress = '',
  [string[]]$Block = @(),
  [string[]]$Redirect = @(),
  [ValidateSet('hotspot', 'direct')][string]$Ap = 'hotspot',
  [switch]$NoForward,
  [string]$Flasher = 'http://127.0.0.1:8000',
  [switch]$Relaunched,
  [switch]$FromTask
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Captures = Join-Path $Root 'captures'
$TaskName = 'HatchHotspotFlash'
# Read back by elevated runs, so writable by administrators only (see Initialize-AdminDir).
$AdminDir = Join-Path $env:ProgramData 'HatchHotspotFlash'

# -FromTask: started by the on-demand scheduled task (already elevated). The task runs the copy of this script
# that hotspot-task-setup.ps1 placed in $AdminDir, and every setting comes from hotspot-params.json there:
# {"mode": "...", "minutes": 3, "hatchAddress": "...", "block": ["..."]}. Neither can be changed without
# administrator rights, so the task does only what an administrator set it up to do.
# The flasher URL is never read from that file: the hotspot passphrase is only ever sent to 127.0.0.1.
if ($FromTask) {
  if ($Root -ne $AdminDir) { throw "-FromTask is for the copy in $AdminDir (made by hotspot-task-setup.ps1)" }
  $params = Get-Content -LiteralPath (Join-Path $AdminDir 'hotspot-params.json') -Raw | ConvertFrom-Json
  $Mode = "$($params.mode)"
  if ($Mode -notin 'check', 'run', 'up', 'down', 'remove') { throw "params: unknown mode '$Mode'" }
  if ($null -ne $params.minutes) { $Minutes = [double]$params.minutes }
  if ($Minutes -le 0 -or $Minutes -gt 30) { throw "params: minutes must be between 0 and 30" }
  $HatchAddress = "$($params.hatchAddress)"
  $Block = @($params.block | Where-Object { $_ })
  $Redirect = @($params.redirect | Where-Object { $_ })
  if ($params.ap) { $Ap = "$($params.ap)" }
  if ($Ap -notin 'hotspot', 'direct') { throw "params: unknown ap '$Ap'" }
  $NoForward = $true -eq $params.noForward
  $Relaunched = $true
}
if ($Flasher -notmatch '^http://127\.0\.0\.1:\d{1,5}$') { throw "Flasher URL must be http://127.0.0.1:<port>" }
$StateFile = Join-Path $AdminDir 'hotspot-state.json'
$HostsFile = Join-Path $env:windir 'System32\drivers\etc\hosts'
$HostsTag = '# hatch-hotspot-flash'
$RuleName = 'HatchHotspotFlash-TCP8000'

# -Block a,b arrives as one string through -File; split it.
$Block = @($Block | ForEach-Object { $_ -split '[,\s]+' } | Where-Object { $_ })
$Redirect = @($Redirect | ForEach-Object { $_ -split '[,\s]+' } | Where-Object { $_ })
foreach ($name in @($Block) + @($Redirect)) {
  if ($name -notmatch '^[A-Za-z0-9][A-Za-z0-9.-]{0,252}$') { throw "Not a host name: $name" }
}
if ($HatchAddress -and $HatchAddress -notmatch '^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$') { throw "Not a BLE address: $HatchAddress" }

# --- Relaunch: WinRT needs Windows PowerShell 5.1; every mode but check needs admin. -------------------------
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
  [Security.Principal.WindowsBuiltInRole]::Administrator)
$needAdmin = $Mode -ne 'check'
if (-not $Relaunched -and ($PSVersionTable.PSEdition -eq 'Core' -or ($needAdmin -and -not $isAdmin))) {
  $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$($MyInvocation.MyCommand.Path)`"",
    '-Mode', $Mode, '-Minutes', $Minutes, '-Flasher', $Flasher, '-Ap', $Ap, '-Relaunched')
  if ($HatchAddress) { $argList += @('-HatchAddress', $HatchAddress) }
  if ($Block.Count) { $argList += @('-Block', ($Block -join ',')) }
  if ($Redirect.Count) { $argList += @('-Redirect', ($Redirect -join ',')) }
  if ($NoForward) { $argList += '-NoForward' }
  $start = @{ FilePath = 'powershell.exe'; ArgumentList = $argList; Wait = $true; PassThru = $true }
  if ($needAdmin -and -not $isAdmin) { $start.Verb = 'RunAs' } else { $start.NoNewWindow = $true }
  $p = Start-Process @start
  exit $p.ExitCode
}
if ($needAdmin -and -not $isAdmin) { throw 'This mode needs an elevated Windows PowerShell.' }

function Initialize-AdminDir {
  # The state file decides what a later elevated "down" changes back, and the task's parameters decide what the
  # task does: a folder an unelevated account could write would let it steer elevated runs.
  if (Test-Path -LiteralPath $AdminDir) {
    $owner = (Get-Acl -LiteralPath $AdminDir).GetOwner([Security.Principal.SecurityIdentifier]).Value
    if ($owner -notin 'S-1-5-32-544', 'S-1-5-18') {
      throw "$AdminDir exists and was not made by an administrator (owner $owner). Delete it and run again."
    }
  } else {
    New-Item -ItemType Directory -Force $AdminDir | Out-Null
  }
  # SYSTEM and Administrators: full control. Users: read. Nothing inherited from ProgramData.
  & icacls $AdminDir /setowner '*S-1-5-32-544' | Out-Null
  & icacls $AdminDir /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' | Out-Null
  if ($LASTEXITCODE) { throw "Could not set permissions on $AdminDir" }
}
if ($needAdmin) { Initialize-AdminDir }

New-Item -ItemType Directory -Force $Captures | Out-Null
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
Start-Transcript -Path (Join-Path $Captures "hotspot-$Stamp.log") | Out-Null
function Say($text) { Write-Host ("{0} {1}" -f (Get-Date -Format 'HH:mm:ss'), $text) }

# --- WinRT helpers --------------------------------------------------------------------------------------------
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Devices.Radios.Radio, Windows.System.Devices, ContentType = WindowsRuntime]
$null = [Windows.Networking.Connectivity.NetworkInformation, Windows.Networking.Connectivity, ContentType = WindowsRuntime]
$null = [Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager, Windows.Networking.NetworkOperators, ContentType = WindowsRuntime]
$AsTaskOp = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
  $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } |
  Select-Object -First 1
$AsTaskAction = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
  $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncAction' } |
  Select-Object -First 1
function Await($op, [type]$resultType) {
  $task = $AsTaskOp.MakeGenericMethod($resultType).Invoke($null, @($op))
  if (-not $task.Wait(60000)) { throw 'WinRT call timed out' }
  $task.Result
}
function AwaitAction($action) {
  $task = $AsTaskAction.Invoke($null, @($action))
  if (-not $task.Wait(60000)) { throw 'WinRT call timed out' }
}

function Get-WifiRadio {
  $null = Await ([Windows.Devices.Radios.Radio]::RequestAccessAsync()) ([Windows.Devices.Radios.RadioAccessStatus])
  $radios = Await ([Windows.Devices.Radios.Radio]::GetRadiosAsync()) ([System.Collections.Generic.IReadOnlyList[Windows.Devices.Radios.Radio]])
  $radio = $radios | Where-Object { $_.Kind -eq [Windows.Devices.Radios.RadioKind]::WiFi } | Select-Object -First 1
  if (-not $radio) { throw 'No Wi-Fi radio found' }
  $radio
}
function Set-WifiRadio([bool]$on) {
  $radio = Get-WifiRadio
  $target = if ($on) { [Windows.Devices.Radios.RadioState]::On } else { [Windows.Devices.Radios.RadioState]::Off }
  if ($radio.State -ne $target) {
    $result = Await ($radio.SetStateAsync($target)) ([Windows.Devices.Radios.RadioAccessStatus])
    if ("$result" -ne 'Allowed') { throw "Wi-Fi radio change refused: $result" }
  }
}
function Get-Tethering {
  $conn = [Windows.Networking.Connectivity.NetworkInformation]::GetInternetConnectionProfile()
  if (-not $conn) { throw 'No Internet connection profile to share (is Ethernet up?)' }
  [Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager]::CreateFromConnectionProfile($conn)
}
function Set-Band($manager, [string]$band) {
  $config = $manager.GetCurrentAccessPointConfiguration()
  if ("$($config.Band)" -ne $band) {
    $config.Band = [Windows.Networking.NetworkOperators.TetheringWiFiBand]$band
    AwaitAction ($manager.ConfigureAccessPointAsync($config))
  }
}

function Invoke-Pktmon {
  # Native stderr must not become a terminating error under ErrorActionPreference=Stop (Windows PowerShell 5.1).
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  try { $out = & pktmon @args 2>&1 | ForEach-Object { "$_" }; [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($out -join ' ').Trim() } }
  finally { $ErrorActionPreference = $old }
}

# --- State file -----------------------------------------------------------------------------------------------
function Save-State($state) { $state | ConvertTo-Json | Set-Content -LiteralPath $StateFile -Encoding UTF8 }
function Read-State {
  if (Test-Path -LiteralPath $StateFile) { Get-Content -LiteralPath $StateFile -Raw | ConvertFrom-Json } else { $null }
}

# --- Hosts file ---------------------------------------------------------------------------------------------
# Only this script's own tagged lines are added and removed. The file is handled as bytes (Latin-1 maps every
# byte to one character and back), so whatever else is in it, in whatever encoding, stays exactly as it was.
$Latin1 = [Text.Encoding]::GetEncoding(28591)
function Add-HostsLines([string[]]$lines) {
  $text = $Latin1.GetString([IO.File]::ReadAllBytes($HostsFile))
  $lead = if ($text.Length -and -not $text.EndsWith("`n")) { "`r`n" } else { '' }
  [IO.File]::AppendAllText($HostsFile, $lead + ($lines -join "`r`n") + "`r`n", $Latin1)
}
function Remove-HostsLines {
  $text = $Latin1.GetString([IO.File]::ReadAllBytes($HostsFile))
  $parts = @([regex]::Split($text, '(?<=\n)'))   # each line with its own line ending
  $kept = @($parts | Where-Object { $_.TrimEnd([char[]]"`r`n") -notlike "*$HostsTag" })
  $removed = $parts.Count - $kept.Count
  if ($removed) { [IO.File]::WriteAllBytes($HostsFile, $Latin1.GetBytes(-join $kept)) }
  $removed
}

# --- Flasher Wi-Fi provisioning -----------------------------------------------------------------------------
# --- Access point without Internet sharing (-Ap direct) --------------------------------------------------------
# A Wi-Fi Direct "legacy" access point: Windows gives clients DHCP on the same 192.168.137.x range, but there is
# no NAT and no DNS proxy, so a client can reach this PC and nothing else. It lives only inside this process
# (mode run). Name and passphrase are random per run and kept in memory only.
$script:ApSsid = $null; $script:ApPass = $null; $script:Publisher = $null; $script:Listener = $null
$script:ApDevices = @()
function Start-DirectAp {
  $null = [Windows.Devices.WiFiDirect.WiFiDirectAdvertisementPublisher, Windows.Devices.WiFiDirect, ContentType = WindowsRuntime]
  $null = [Windows.Security.Credentials.PasswordCredential, Windows.Security.Credentials, ContentType = WindowsRuntime]
  $chars = (48..57) + (97..122)
  $script:ApSsid = 'HatchSetup-' + (-join ($chars | Get-Random -Count 4 | ForEach-Object { [char]$_ }))
  $script:ApPass = -join (1..12 | ForEach-Object { [char]($chars | Get-Random) })
  $script:Listener = New-Object Windows.Devices.WiFiDirect.WiFiDirectConnectionListener
  try {
    Register-ObjectEvent -InputObject $script:Listener -EventName ConnectionRequested -SourceIdentifier HatchApRequest | Out-Null
  } catch { Say "  access point: cannot listen for join requests here ($($_.Exception.Message)); continuing without" }
  $pub = New-Object Windows.Devices.WiFiDirect.WiFiDirectAdvertisementPublisher
  $pub.Advertisement.IsAutonomousGroupOwnerEnabled = $true
  $legacy = $pub.Advertisement.LegacySettings
  $legacy.IsEnabled = $true
  $legacy.Ssid = $script:ApSsid
  $credential = New-Object Windows.Security.Credentials.PasswordCredential
  $credential.Password = $script:ApPass
  $legacy.Passphrase = $credential
  $pub.Start()
  $script:Publisher = $pub
  for ($i = 0; $i -lt 20 -and "$($pub.Status)" -ne 'Started'; $i++) { Start-Sleep -Milliseconds 500 }
  if ("$($pub.Status)" -ne 'Started') { throw "Access point did not start: $($pub.Status)" }
}
function Stop-DirectAp {
  Unregister-Event -SourceIdentifier HatchApRequest -ErrorAction SilentlyContinue
  foreach ($device in $script:ApDevices) { try { $device.Dispose() } catch {} }
  $script:ApDevices = @()
  if ($script:Publisher) { try { $script:Publisher.Stop() } catch {}; $script:Publisher = $null }
}
function Pump-Ap {
  # Accept clients that ask to join the direct access point (Windows queues the requests as events).
  if (-not $script:Publisher) { return }
  foreach ($queued in @(Get-Event -SourceIdentifier HatchApRequest -ErrorAction SilentlyContinue)) {
    Remove-Event -EventIdentifier $queued.EventIdentifier
    try {
      $request = $queued.SourceEventArgs.GetConnectionRequest()
      $id = $request.DeviceInformation.Id
      Say "  access point: join request from '$($request.DeviceInformation.Name)'"
      $device = Await ([Windows.Devices.WiFiDirect.WiFiDirectDevice]::FromIdAsync($id)) ([Windows.Devices.WiFiDirect.WiFiDirectDevice])
      $script:ApDevices += $device
      $pairs = @($device.GetConnectionEndpointPairs() | ForEach-Object { "$($_.RemoteHostName)" })
      Say "  access point: accepted, status $($device.ConnectionStatus), address $($pairs -join ', ')"
    } catch { Say "  access point: accept failed: $($_.Exception.Message)" }
  }
}

function Invoke-Flasher([string]$action, [hashtable]$body, [int]$limit) {
  $json = $body | ConvertTo-Json -Compress
  try {
    Invoke-RestMethod -Uri "$Flasher/api/$action" -Method Post -Body $json -ContentType 'application/json' `
      -Headers @{ Origin = $Flasher } -TimeoutSec 15 | Out-Null
  } catch {
    $code = $null
    if ($_.Exception.Response) { $code = [int]$_.Exception.Response.StatusCode }
    return @{ error = "request refused (HTTP $code)" }   # never echo the request body
  }
  $started = Get-Date
  while ($true) {
    Start-Sleep 1
    Pump-Ap
    $status = Invoke-RestMethod -Uri "$Flasher/api/status" -TimeoutSec 10
    if (-not $status.busy) { return @{ status = $status; error = $status.error } }
    if (((Get-Date) - $started).TotalSeconds -gt $limit) { return @{ status = $status; error = "still busy after $limit s" } }
  }
}
function Send-HotspotToHatch($manager) {
  $ssid = $script:ApSsid
  $status = Invoke-RestMethod -Uri "$Flasher/api/status" -TimeoutSec 10
  if (-not ($status.devices | Where-Object { $_.address -eq $HatchAddress })) {
    Say "Flasher: $HatchAddress not in its device list; running a BLE scan first (no command is sent)"
    $r = Invoke-Flasher 'scan' @{} 60
    if (-not ($r.status.devices | Where-Object { $_.address -eq $HatchAddress })) { throw "BLE scan did not find $HatchAddress" }
  }
  Say "Flasher: asking $HatchAddress which Wi-Fi networks it sees"
  $r = Invoke-Flasher 'wifi_scan' @{ address = $HatchAddress; confirm = $true } 90
  if ($r.error) { throw "flasher wifi_scan: $($r.error)" }
  $seen = @($r.status.wifi.networks | ForEach-Object { $_.ssid })
  Say "Flasher: Hatch sees $($seen.Count) networks; hotspot visible: $($seen -contains $ssid)"
  if ($seen -notcontains $ssid) { throw "The Hatch does not see the hotspot '$ssid'; not sending credentials" }
  Say 'Flasher: sending the hotspot name and passphrase to the Hatch (passphrase not shown)'
  $r = Invoke-Flasher 'wifi_configure' @{ address = $HatchAddress; confirm = $true; ssid = $ssid; password = $script:ApPass } 120
  $wifi = $r.status.wifi
  Say "Flasher: wifi_configure error=$($r.error) accepted=$($wifi.credentials_accepted) status=$($wifi.status) reason=$($wifi.reason)"
  if ($r.error -or -not $wifi.credentials_accepted) { throw 'The Hatch did not accept the hotspot credentials' }
}

function Show-Clients($manager) {
  if ($Ap -eq 'direct') {
    $seen = @(Get-NetNeighbor -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object {
        $_.IPAddress -like '192.168.137.*' -and $_.IPAddress -notlike '*.255' -and $_.State -ne 'Unreachable' -and $_.LinkLayerAddress -notmatch '^(00-){5}00$|^FF-' })
    Say "  access point clients: $(($seen | ForEach-Object { "$($_.LinkLayerAddress) $($_.IPAddress) $($_.State)" }) -join '; ')"
    return
  }
  try {
    foreach ($client in $manager.GetTetheringClients()) {
      $names = @($client.HostNames | ForEach-Object { $_.CanonicalName }) -join ', '
      Say "  hotspot client $($client.MacAddress): $names"
    }
  } catch { Say "  (could not list hotspot clients: $($_.Exception.Message))" }
}

# --- up / down ------------------------------------------------------------------------------------------------
function Invoke-Up {
  if (Read-State) { Say 'A previous run left state behind; cleaning it up first'; Invoke-Down }
  $state = [ordered]@{ started = (Get-Date).ToString('s'); radioWasOn = $null; bandBefore = $null; tethering = $false
    firewallRule = $false; hosts = @(); pktmonFilter = $false; etl = $null; pcapng = $null }
  Save-State $state
  try {
    $state.radioWasOn = ((Get-WifiRadio).State -eq [Windows.Devices.Radios.RadioState]::On); Save-State $state
    Set-WifiRadio $true
    Say 'Wi-Fi radio on'
    Start-Sleep 3

    $manager = $null
    if ($Ap -eq 'direct') {
      $state.direct = $true; Save-State $state
      Start-DirectAp
      Say "Access point started (Wi-Fi Direct, no Internet sharing)"
    } else {
      $manager = Get-Tethering
      $state.bandBefore = "$($manager.GetCurrentAccessPointConfiguration().Band)"; Save-State $state
      Set-Band $manager 'TwoPointFourGigahertz'
      Say "Hotspot band set to 2.4 GHz (was $($state.bandBefore))"

      if ("$($manager.TetheringOperationalState)" -ne 'On') {
        $result = Await ($manager.StartTetheringAsync()) ([Windows.Networking.NetworkOperators.NetworkOperatorTetheringOperationResult])
        if ("$($result.Status)" -ne 'Success') { throw "Hotspot did not start: $($result.Status) $($result.AdditionalErrorMessage)" }
      }
      $state.tethering = $true; Save-State $state
      $config = $manager.GetCurrentAccessPointConfiguration()
      $script:ApSsid = $config.Ssid; $script:ApPass = $config.Passphrase
    }

    $scope = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\SharedAccess\Parameters' -ErrorAction SilentlyContinue).ScopeAddress
    if (-not $scope) { $scope = '192.168.137.1' }
    $ip = $null
    for ($i = 0; $i -lt 30 -and -not $ip; $i++) {
      $ip = Get-NetIPAddress -IPAddress $scope -AddressFamily IPv4 -ErrorAction SilentlyContinue
      if (-not $ip) { Start-Sleep 1 }
    }
    if (-not $ip) { throw "The hotspot address $scope did not appear" }
    $octets = $scope.Split('.')
    $subnet = "$($octets[0]).$($octets[1]).$($octets[2]).0/24"
    $state.gateway = $scope; $state.subnet = $subnet; $state.interface = $ip.InterfaceAlias; Save-State $state
    Say "$(if ($Ap -eq 'direct') { 'Access point' } else { 'Hotspot' }) on: SSID '$($script:ApSsid)', gateway $scope ($subnet) on '$($ip.InterfaceAlias)'"

    if ($NoForward) {
      # Hotspot clients keep DHCP and DNS from this PC, but Windows stops passing their packets on to the
      # Internet: with forwarding off on the hotspot interface nothing a client sends leaves this PC.
      $before = Get-NetIPInterface -InterfaceAlias $ip.InterfaceAlias -AddressFamily IPv4
      $state.noForwardIf = $ip.InterfaceAlias; $state.forwardingBefore = "$($before.Forwarding)"; Save-State $state
      Set-NetIPInterface -InterfaceAlias $ip.InterfaceAlias -AddressFamily IPv4 -Forwarding Disabled
      $after = Get-NetIPInterface -InterfaceAlias $ip.InterfaceAlias -AddressFamily IPv4
      Say "Forwarding on '$($ip.InterfaceAlias)': was $($before.Forwarding), now $($after.Forwarding) (clients reach only this PC)"
    }

    # Port 80 only when this PC answers for Hatch's names (time_responder.py).
    $ports = @('8000'); if ($Redirect.Count -or $Ap -eq 'direct') { $ports += '80' }
    Remove-NetFirewallRule -Name "$RuleName-DNS", "$RuleName-DHCP" -ErrorAction SilentlyContinue
    if ($Ap -eq 'direct') {   # own DNS answerer, and DHCP requests from clients that have no address yet
      New-NetFirewallRule -Name "$RuleName-DNS" -DisplayName 'Hatch access point DNS (temporary)' -Direction Inbound `
        -Action Allow -Protocol UDP -LocalPort 53 -LocalAddress $scope -RemoteAddress $subnet -Profile Any | Out-Null
      New-NetFirewallRule -Name "$RuleName-DHCP" -DisplayName 'Hatch access point DHCP (temporary)' -Direction Inbound `
        -Action Allow -Protocol UDP -LocalPort 67 -InterfaceAlias $ip.InterfaceAlias -Profile Any | Out-Null
      Say "Firewall: allowed UDP 53 from $subnet and DHCP on '$($ip.InterfaceAlias)'"
    }
    Remove-NetFirewallRule -Name $RuleName -ErrorAction SilentlyContinue
    New-NetFirewallRule -Name $RuleName -DisplayName 'Hatch hotspot flasher (temporary)' -Direction Inbound `
      -Action Allow -Protocol TCP -LocalPort $ports -LocalAddress $scope -RemoteAddress $subnet -Profile Any | Out-Null
    $state.firewallRule = $true; Save-State $state
    Say "Firewall: allowed TCP $($ports -join ', ') to $scope from $subnet"

    if ($Block.Count -or $Redirect.Count) {
      $lines = @($Block | ForEach-Object { "0.0.0.0 $_ $HostsTag" }) + @($Redirect | ForEach-Object { "$scope $_ $HostsTag" })
      $state.hosts = @($Block) + @($Redirect); Save-State $state
      Add-HostsLines $lines
      ipconfig /flushdns | Out-Null
      Say "Hosts: blocked [$($Block -join ', ')]; redirected to ${scope}: [$($Redirect -join ', ')]"
    } else { Say 'Hosts: nothing blocked or redirected' }

    # pktmon has one filter list and one capture for the whole PC, and can only remove all filters at once.
    # So this run records only when it finds no filters, and later stops and removes only what it started.
    $etl = Join-Path $Captures "hotspot-$Stamp.etl"
    $existing = Invoke-Pktmon filter list
    if ($existing.Text -match '---') {   # a filter table (its ruled line) rather than the one-line "no filters"
      Say 'Capture: skipped. pktmon already has filters of its own; they are left alone.'
    } else {
      $state.pktmonFilter = $true; Save-State $state
      $r = Invoke-Pktmon filter add HatchHotspot -i $subnet
      if ($r.Code) { throw "pktmon filter add failed ($($r.Code)): $($r.Text)" }
      $r = Invoke-Pktmon start --capture --comp nics --pkt-size 0 --file-name $etl
      if ($r.Code) {
        $null = Invoke-Pktmon filter remove
        $state.pktmonFilter = $false; Save-State $state
        Say "Capture: skipped. pktmon did not start, probably because a capture is already running ($($r.Code)): $($r.Text)"
      } else {
        $state.etl = $etl; Save-State $state
        Say "Capture: pktmon recording $subnet to $etl"
      }
    }
    return $manager
  } catch {
    Say "up failed: $($_.Exception.Message)"
    Invoke-Down
    throw
  }
}

function Invoke-Down {
  $state = Read-State
  if (-not $state) { Say 'down: nothing recorded; nothing to undo'; return }
  $problems = @()
  if ($state.etl) {
    try {
      $r = Invoke-Pktmon stop
      Say "pktmon stop: $($r.Code) $($r.Text)"
      $pcap = [IO.Path]::ChangeExtension($state.etl, '.pcapng')
      if (Test-Path -LiteralPath $state.etl) {
        $r = Invoke-Pktmon etl2pcap $state.etl --out $pcap
        Say "pktmon etl2pcap: $($r.Code) $($r.Text)"
      }
      if (Test-Path -LiteralPath $pcap) { Say "Capture saved: $pcap ($((Get-Item -LiteralPath $pcap).Length) bytes)" }
      else { $problems += 'pcapng not written' }
    } catch { $problems += "pktmon: $($_.Exception.Message)" }
  }
  if ($state.pktmonFilter) { $null = Invoke-Pktmon filter remove }   # only ever this run's own filter
  try {   # time_responder.py (started unelevated beforehand) leaves its PID here; stop it.
    $pidFile = Join-Path $env:LOCALAPPDATA 'HatchFlasher\time-responder.pid'
    if (Test-Path -LiteralPath $pidFile) {
      $responderPid = [int](Get-Content -LiteralPath $pidFile -Raw).Trim()
      $proc = Get-CimInstance Win32_Process -Filter "ProcessId = $responderPid" -ErrorAction SilentlyContinue
      if ($proc -and $proc.CommandLine -like '*time_responder.py*') { Stop-Process -Id $responderPid -Force; Say 'Time responder stopped' }
      Remove-Item -LiteralPath $pidFile -ErrorAction SilentlyContinue
    }
  } catch { $problems += "time responder: $($_.Exception.Message)" }
  Remove-NetFirewallRule -Name "$RuleName-DNS", "$RuleName-DHCP" -ErrorAction SilentlyContinue
  if ($script:Publisher) { Stop-DirectAp; Say 'Access point off' }
  if ($state.noForwardIf) {
    try {
      $now = Get-NetIPInterface -InterfaceAlias $state.noForwardIf -AddressFamily IPv4 -ErrorAction Stop
      Set-NetIPInterface -InterfaceAlias $state.noForwardIf -AddressFamily IPv4 -Forwarding $state.forwardingBefore
      Say "Forwarding on '$($state.noForwardIf)': was $($now.Forwarding) at the end of the run, put back to $($state.forwardingBefore)"
    } catch { Say "Forwarding: interface '$($state.noForwardIf)' already gone ($($_.Exception.Message))" }
  }
  if ($state.firewallRule) {
    try { Remove-NetFirewallRule -Name $RuleName -ErrorAction Stop; Say 'Firewall rule removed' }
    catch { if (Get-NetFirewallRule -Name $RuleName -ErrorAction SilentlyContinue) { $problems += "firewall: $($_.Exception.Message)" } }
  }
  try {
    $removed = Remove-HostsLines
    if ($removed) {
      ipconfig /flushdns | Out-Null
      Say "Hosts: removed $removed line(s)"
    }
  } catch { $problems += "hosts: $($_.Exception.Message)" }
  try {
    $manager = Get-Tethering
    if ("$($manager.TetheringOperationalState)" -ne 'Off') {
      $result = Await ($manager.StopTetheringAsync()) ([Windows.Networking.NetworkOperators.NetworkOperatorTetheringOperationResult])
      if ("$($result.Status)" -ne 'Success') { $problems += "hotspot stop: $($result.Status)" } else { Say 'Hotspot off' }
    }
    if ($state.bandBefore) { Set-Band $manager $state.bandBefore; Say "Hotspot band back to $($state.bandBefore)" }
  } catch { $problems += "hotspot: $($_.Exception.Message)" }
  try {
    $radioOn = $true -eq $state.radioWasOn
    Set-WifiRadio $radioOn
    Say "Wi-Fi radio $(if ($radioOn) { 'left on (it was on before)' } else { 'off' })"
  } catch { $problems += "radio: $($_.Exception.Message)" }
  if ($problems.Count) {
    Say "down finished with problems (state file kept; run -Mode down again): $($problems -join '; ')"
  } else {
    Remove-Item -LiteralPath $StateFile -ErrorAction SilentlyContinue
    Say 'down finished; everything undone'
  }
}

function Invoke-Check {
  Say "Elevated: $isAdmin; started by the scheduled task: $([bool]$FromTask)"
  $radio = Get-WifiRadio
  Say "Wi-Fi radio: $($radio.Name) $($radio.State)"
  $conn = [Windows.Networking.Connectivity.NetworkInformation]::GetInternetConnectionProfile()
  Say "Shared connection: $($conn.ProfileName)"
  $cap = [Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager]::GetTetheringCapabilityFromConnectionProfile($conn)
  $manager = Get-Tethering
  $config = $manager.GetCurrentAccessPointConfiguration()
  Say "Hotspot: capability $cap, state $($manager.TetheringOperationalState), SSID '$($config.Ssid)', band $($config.Band), 2.4 GHz supported $($config.IsBandSupported('TwoPointFourGigahertz'))"
  Say "pktmon: $((Get-Command pktmon -ErrorAction SilentlyContinue).Source)"
  try { $s = Invoke-RestMethod "$Flasher/api/status" -TimeoutSec 3; Say "Flasher: up, image $($s.images.esphome.filename), advertise $($s.advertise)" }
  catch { Say 'Flasher: not running' }
  Say "State file: $(if (Test-Path -LiteralPath $StateFile) { 'present (a run was not cleaned up)' } else { 'none' })"
  Say "Hosts lines tagged ${HostsTag}: $(@(Get-Content -LiteralPath $HostsFile | Where-Object { $_ -like "*$HostsTag" }).Count)"
}

# --- Main -----------------------------------------------------------------------------------------------------
$exit = 0
try {
  switch ($Mode) {
    'check' { Invoke-Check }
    'down' { Invoke-Down }
    'remove' {
      Invoke-Down
      if (Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue) {
        Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false
        Say "Scheduled task $TaskName deleted"
      } else { Say "Scheduled task $TaskName not present" }
      # What the task ran and read. This script itself may be that copy: PowerShell has it in memory by now.
      foreach ($name in 'hotspot-flash.ps1', 'hotspot-params.json') {
        Remove-Item -LiteralPath (Join-Path $AdminDir $name) -Force -ErrorAction SilentlyContinue
      }
    }
    'up' { if ($Ap -eq 'direct') { throw 'The direct access point only lives inside mode run.' }; $null = Invoke-Up; Say "up done. Undo with: -Mode down" }
    'run' {
      try {
        $manager = Invoke-Up
        if ($HatchAddress) { Send-HotspotToHatch $manager }
        $until = (Get-Date).AddMinutes($Minutes)
        Say "Capturing until $($until.ToString('HH:mm:ss')). Press Enter to stop early."
        $next = Get-Date
        while ((Get-Date) -lt $until) {
          $key = $false; try { $key = [Console]::KeyAvailable -and [Console]::ReadKey($true).Key -eq 'Enter' } catch {}
          if ($key) { Say 'Stopped early'; break }
          Pump-Ap
          if ((Get-Date) -ge $next) { Show-Clients $manager; $next = (Get-Date).AddSeconds(30) }
          Start-Sleep -Milliseconds 250
        }
      } finally {
        Invoke-Down
      }
    }
  }
} catch {
  Say "ERROR: $($_.Exception.Message)"
  $exit = 1
} finally {
  Stop-Transcript | Out-Null
}
if ($Relaunched -and -not $FromTask -and $Mode -ne 'check') { Start-Sleep 10 }   # leave the elevated window readable briefly
exit $exit
