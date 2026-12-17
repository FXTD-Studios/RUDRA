param([Parameter(Mandatory)][string]$Root, [Parameter(Mandatory)][string]$Output, [string]$Camera = "camera")
$ErrorActionPreference = "Stop"
if (Test-Path -LiteralPath $Output) { throw "Use a fresh output file." }
$groups = [ordered]@{
    'queue.v1' = @("colour4/*.queue.json",8)
    'queue_state.v1' = @("colour4/*.queue.json.state.json",8)
    'video_provenance.v1' = @("colour4/*.mkv.json",8)
    'master_provenance.v1' = @("pytest1/test_master_*_0/take.001.json",4)
    'input_analysis.v1' = @("$Camera/cuts_input_analysis.json",1)
    'hdr_qa.v2' = @("delivery/*_qa.json",12)
}
$results = foreach ($name in $groups.Keys) {
    $schema = Join-Path $PSScriptRoot "../../docs/schemas/rudra.$name.schema.json"
    $pattern, $count = $groups[$name]
    $files = @(Get-ChildItem -Path (Join-Path $Root $pattern) -File | Sort-Object FullName)
    if ($files.Count -ne $count) { throw "Incomplete sample for $name ($($files.Count) of $count)" }
    foreach ($file in $files) {
        $ok = Test-Json -LiteralPath $file.FullName -SchemaFile $schema -ErrorAction Continue
        [pscustomobject]@{
            contract = $name
            sample = "$($file.Directory.Name)/$($file.Name)"
            sha256 = (Get-FileHash -LiteralPath $file.FullName).Hash
            schema_sha256 = (Get-FileHash -LiteralPath $schema).Hash
            valid = [bool]$ok
        }
    }
}
$results | ConvertTo-Json | Set-Content -LiteralPath $Output -Encoding utf8
$results | Group-Object contract,valid | Format-Table Name,Count
if ($results.Where({!$_.valid}).Count) { throw "Producer validation failed" }


