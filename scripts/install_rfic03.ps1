param
(
    [string]$BaseUri = 'http://172.16.236.220:5025'
)

$ErrorActionPreference = 'Stop'
$BaseUri = $BaseUri.TrimEnd('/')
$headers = @{'X-Device-Control' = '1'}
$about = Invoke-RestMethod -Uri "$BaseUri/api/mcu" -TimeoutSec 5
if ($about.storage.record_version -lt 7)
{
    throw 'Install firmware v0.6.0 or later before importing the three-wire set.'
}
$deadline = [DateTime]::UtcNow.AddSeconds(30)
do
{
    $catalog = Invoke-RestMethod -Uri "$BaseUri/api/library" -TimeoutSec 5
    if (!$catalog.scanning)
    {
        break
    }
    Start-Sleep -Milliseconds 200
}
while ([DateTime]::UtcNow -lt $deadline)
if ($catalog.scanning)
{
    throw 'Flash catalog is still scanning. No set was written.'
}
while ($true)
{
    foreach ($entry in $catalog.sets)
    {
        if ($entry.bus -eq 2 -and $entry.name -eq 'RFIC03')
        {
            Write-Output "RFIC03 already exists (slot $($entry.id)); preserved without changes."
            return
        }
    }
    if ($null -eq $catalog.next)
    {
        break
    }
    $catalog = Invoke-RestMethod -Uri "$BaseUri/api/library" -Method Post -Headers $headers `
        -ContentType 'text/plain' -Body "list $($catalog.next)`n" -TimeoutSec 5
}
$snapshotPath = Join-Path (Split-Path -Parent $PSScriptRoot) 'firmware/presets/RFIC03.txt'
$snapshot = [IO.File]::ReadAllText($snapshotPath).Replace("`r`n", "`n")
$body = [Text.Encoding]::UTF8.GetBytes("save 192 6`nRFIC03`n" + $snapshot)
# Exactly one save request. A lost HTTP reply must not cause an automatic retry.
$result = Invoke-RestMethod -Uri "$BaseUri/api/library" -Method Post -Headers $headers `
    -ContentType 'text/plain' -Body $body -TimeoutSec 10
$deadline = [DateTime]::UtcNow.AddSeconds(15)
while ($result.busy -and [DateTime]::UtcNow -lt $deadline)
{
    Start-Sleep -Milliseconds 100
    $result = Invoke-RestMethod -Uri "$BaseUri/api/commands" -TimeoutSec 5
}
if ($result.busy -or !$result.has_saved -or !$result.save_ok -or $result.name -ne 'RFIC03' -or $result.error)
{
    throw 'Save was not confirmed. Check the mini-disk before retrying.'
}
Write-Output "Saved RFIC03 in SPI slot $($result.id). No SPI commands were transmitted."
