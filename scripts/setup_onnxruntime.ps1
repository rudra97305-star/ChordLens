# Copyright (C) 2026 Rudra Balpande
# SPDX-License-Identifier: AGPL-3.0-only

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$thirdPartyDir = Join-Path $repoRoot 'ThirdParty'
$targetDir = Join-Path $thirdPartyDir 'onnxruntime'
$targetLib = Join-Path $targetDir 'lib\onnxruntime.lib'

if (Test-Path $targetLib) {
    Write-Host "ONNX Runtime already present at $targetLib"
    exit 0
}

$version = 'v1.14.1-neuralnote.1'
$dirName = "onnxruntime-$version-windows-x86_64"
$archiveName = "$dirName.tar.gz"
$archivePath = Join-Path $repoRoot $archiveName
$url = "https://github.com/tiborvass/libonnxruntime-neuralnote/releases/download/$version/$archiveName"

New-Item -ItemType Directory -Force -Path $thirdPartyDir | Out-Null

Write-Host "Downloading $url ..."
curl.exe -fSL --ssl-no-revoke $url -o $archivePath
if ($LASTEXITCODE -ne 0) {
    throw "Failed to download ONNX Runtime archive."
}

if (Test-Path $targetDir) {
    Remove-Item -Recurse -Force $targetDir
}
$extractedDir = Join-Path $thirdPartyDir $dirName
if (Test-Path $extractedDir) {
    Remove-Item -Recurse -Force $extractedDir
}

tar -C $thirdPartyDir -xzf $archivePath
if ($LASTEXITCODE -ne 0) {
    throw "Failed to extract $archivePath"
}

Rename-Item -Path $extractedDir -NewName 'onnxruntime'
Remove-Item -Force $archivePath

Write-Host "ONNX Runtime installed to $targetDir"
