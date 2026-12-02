# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 Troy Dontigney
#
# Propagates the version from the VERSION file at the repository root into the
# website's download links and version labels.
#
# VERSION is the single source of truth. The app binary reads it through
# CMakeLists.txt -> src/Core/Version.h.in, and the installer reads it through
# installer/package.bat -> installer/clarity.iss. The website is plain static
# HTML with no build step, so it needs this stamping pass.
#
#   pwsh tools/sync_version.ps1           # rewrite site HTML to match VERSION
#   pwsh tools/sync_version.ps1 -Check    # fail (exit 1) if anything is stale
#
# -Check is what CI runs, so a version bump that forgets the website cannot be
# merged. Run it before tagging a release.
#
# Keep this file pure ASCII: Windows PowerShell 5.1 reads BOM-less scripts as
# ANSI, and a UTF-8 em dash decodes into a character it treats as a quote.

[CmdletBinding()]
param(
    # Report drift and exit non-zero instead of writing any files.
    [switch]$Check
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$versionFile = Join-Path $repoRoot 'VERSION'

if (-not (Test-Path -LiteralPath $versionFile)) {
    Write-Error "Version file not found: $versionFile"
}

# A byte-order mark would be read literally by package.bat's "for /f" and by
# Inno Setup's FileRead, producing a mangled installer filename, so reject it.
$versionBytes = [System.IO.File]::ReadAllBytes($versionFile)
if ($versionBytes.Length -ge 3 -and $versionBytes[0] -eq 0xEF -and $versionBytes[1] -eq 0xBB -and $versionBytes[2] -eq 0xBF) {
    Write-Error "VERSION must be plain ASCII with no byte-order mark: $versionFile"
}

$version = ([System.IO.File]::ReadAllText($versionFile)).Trim()
if ($version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+[0-9A-Za-z.\-+]*$') {
    Write-Error "VERSION must start with MAJOR.MINOR.PATCH, got '$version'"
}

$tag = "v$version"
$asset = "ClaritySetup-$version.exe"
$downloadUrl = "https://github.com/EpicSalvation/Clarity/releases/download/$tag/$asset"

Write-Host "VERSION = $version"

# --- Files that carry the version, and how it appears in each -------------
# Each rule is a regex plus its replacement, listed against the files that are
# expected to contain it. A rule that matches nothing is reported as a problem
# rather than silently leaving a stale version on the page.
$rules = @(
    @{
        Name        = 'download URL'
        Pattern     = 'https://github\.com/EpicSalvation/Clarity/releases/download/v[^/"]+/ClaritySetup-[^"]*\.exe'
        Replacement = $downloadUrl
        Files       = @('site/index.html', 'site/features.html')
    },
    @{
        Name        = 'hero version badge'
        Pattern     = '(?<=<p class="hero-badge">)v[^<]*'
        Replacement = $tag
        Files       = @('site/index.html')
    },
    @{
        Name        = 'system requirements line'
        Pattern     = '(?<=<p class="system-req">)v[^\s<&]*'
        Replacement = $tag
        Files       = @('site/index.html')
    }
)

$stale = New-Object System.Collections.Generic.List[string]
$updated = New-Object System.Collections.Generic.List[string]
$problems = New-Object System.Collections.Generic.List[string]

# Files are read and written as raw text so line endings and any byte-order
# mark survive the round trip untouched.
$relativePaths = $rules | ForEach-Object { $_.Files } | Select-Object -Unique
foreach ($relative in $relativePaths) {
    $path = Join-Path $repoRoot $relative
    if (-not (Test-Path -LiteralPath $path)) {
        $problems.Add("missing file: $relative")
        continue
    }

    $bytes = [System.IO.File]::ReadAllBytes($path)
    $hasBom = $bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF
    $original = [System.IO.File]::ReadAllText($path)
    $content = $original

    foreach ($rule in $rules) {
        if ($rule.Files -notcontains $relative) { continue }
        $matched = [regex]::Matches($content, $rule.Pattern)
        if ($matched.Count -eq 0) {
            $problems.Add("$relative has no match for the $($rule.Name): the markup changed, so update tools/sync_version.ps1")
            continue
        }
        # '$' is the substitution character in a replacement string, so escape it.
        $replacement = $rule.Replacement.Replace('$', '$$')
        $content = [regex]::Replace($content, $rule.Pattern, $replacement)
    }

    if ($content -eq $original) { continue }

    $stale.Add($relative)
    if (-not $Check) {
        $encoding = New-Object System.Text.UTF8Encoding($hasBom)
        [System.IO.File]::WriteAllText($path, $content, $encoding)
        $updated.Add($relative)
    }
}

# --- Guard against the version being re-hardcoded elsewhere ---------------
$guards = @(
    @{
        File    = 'installer/clarity.iss'
        Pattern = '^\s*#define\s+MyAppVersion\s+"'
        Message = 'installer/clarity.iss hardcodes MyAppVersion; it must read ..\VERSION or take /DMyAppVersion'
    },
    @{
        File    = 'installer/package.bat'
        Pattern = 'ClaritySetup-[0-9]'
        Message = 'installer/package.bat hardcodes an installer filename; use %APP_VERSION% instead'
    },
    @{
        File    = 'CMakeLists.txt'
        Pattern = '^\s*project\s*\(\s*Clarity\s+VERSION\s+[0-9]'
        Message = 'CMakeLists.txt hardcodes the project version; it must come from the VERSION file'
    }
)
foreach ($guard in $guards) {
    $path = Join-Path $repoRoot $guard.File
    if (-not (Test-Path -LiteralPath $path)) {
        $problems.Add("missing file: $($guard.File)")
        continue
    }
    $text = [System.IO.File]::ReadAllText($path)
    if ([regex]::IsMatch($text, $guard.Pattern, 'Multiline')) {
        $problems.Add($guard.Message)
    }
}

# --- Report ---------------------------------------------------------------
foreach ($problem in $problems) { Write-Host "PROBLEM: $problem" }

if ($Check) {
    foreach ($file in $stale) { Write-Host "STALE:   $file" }
    if ($stale.Count -gt 0 -or $problems.Count -gt 0) {
        Write-Host ''
        Write-Host "Version strings are out of sync with VERSION ($version)."
        Write-Host 'Fix any problems above, then run: pwsh tools/sync_version.ps1'
        exit 1
    }
    Write-Host "OK: every version string matches VERSION ($version)."
    exit 0
}

foreach ($file in $updated) { Write-Host "UPDATED: $file" }
if ($updated.Count -eq 0) { Write-Host 'Nothing to update.' }
if ($problems.Count -gt 0) { exit 1 }
exit 0
