# Windows' virus scanner as on a PC at home: defender.ps1 on. What it found since: defender.ps1 found, which fails if that is anything.
if ($args[0] -eq 'on') {
    Get-MpPreference | Select-Object ExclusionPath, Disable* | Format-List
    foreach ($path in (Get-MpPreference).ExclusionPath) { Remove-MpPreference -ExclusionPath $path }
    Set-MpPreference -DisableRealtimeMonitoring $false -DisableBehaviorMonitoring $false -DisableIOAVProtection $false -DisableScriptScanning $false -DisableArchiveScanning $false
    for ($i = 0; $i -lt 30 -and -not (Get-MpComputerStatus).RealTimeProtectionEnabled; $i++) { Start-Sleep 1 }
    Get-MpComputerStatus | Select-Object AMRunningMode, RealTimeProtectionEnabled, BehaviorMonitorEnabled, IoavProtectionEnabled, AntivirusSignatureLastUpdated | Format-List
    "Defender's real-time protection is $(if ((Get-MpComputerStatus).RealTimeProtectionEnabled) { 'ON' } else { 'OFF: this run says nothing about it' })"
} else {
    "real-time protection at the end: $((Get-MpComputerStatus).RealTimeProtectionEnabled)"
    $found = @(Get-MpThreatDetection); $found | Format-List; if ($found) { exit 1 }
}
