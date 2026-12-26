param([string]$Version)

$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrEmpty($Version)) {
    $Version = (Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\VERSION.txt') -Raw).Trim()
}

# Windows FILEVERSION stores four unsigned 16-bit components. The last is 0.
if ($Version -notmatch '\A(0|[1-9][0-9]{0,4})(\.(0|[1-9][0-9]{0,4})){2}\z' -or
    ([version]$Version).Major -gt 65535 -or ([version]$Version).Minor -gt 65535 -or
    ([version]$Version).Build -gt 65535) {
    throw 'Expected X.Y.Z with three decimal components from 0 to 65535 and no leading zeroes.'
}
$Version
