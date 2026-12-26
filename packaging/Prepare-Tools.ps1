#Requires -Version 5.1
<#
.SYNOPSIS
Prepare the Windows x64 packaging tools for driver\BuildPackage.ps1 -KitRoot.
.DESCRIPTION
Choose -Download to fetch two specific NuGet packages from Microsoft, or
-OfflineFolder to use local copies. Review the licenses before proceeding.
https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.26100.6584/License
https://aka.ms/WinSDKLicenseURL

Destination must be a new absolute local directory. OfflineFolder accepts
wdk.zip and sdk-tools.nupkg or the original versioned NuGet filenames.
Only the packaging tools, dependencies and license information are extracted.
This script runs no kit executables and does not change system settings.
.EXAMPLE
.\Prepare-Tools.ps1 -Destination C:\Lab\Kit -OfflineFolder C:\Lab\Downloads
.EXAMPLE
.\Prepare-Tools.ps1 -Destination C:\Lab\Kit -Download
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateNotNullOrEmpty()][string]$Destination,
    [Parameter(Mandatory,ParameterSetName='Online')][switch]$Download,
    [Parameter(Mandatory,ParameterSetName='Local')][ValidateNotNullOrEmpty()][string]$OfflineFolder
)
Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'
$version = '10.0.26100.6584'
$tools = '10.0.26100.0'
$files86 = "bin/$tools/x86"
$files64 = "bin/$tools/x64"
$wdk = [ordered]@{
    'LICENSE.txt' = 'WDK-LICENSE.txt'
    "c/tools/$tools/x64/infverif.exe" = "Tools/$tools/x64/InfVerif.exe"
}
foreach ($name in @('Inf2Cat.exe', 'WindowsProtectedFiles.xml',
    'Microsoft.UniversalStore.HardwareWorkflow.Cabinets.dll',
    'Microsoft.UniversalStore.HardwareWorkflow.Catalogs.dll',
    'Microsoft.UniversalStore.HardwareWorkflow.InfReader.dll',
    'Microsoft.UniversalStore.HardwareWorkflow.SubmissionBuilder.dll')) {
    $wdk["c/$files86/$name"] = "$files86/$name"
}
# The external SignTool manifest references AppxSip, which references
# AppxPackaging and then OpcServices. Keep the corresponding DLL manifests.
$sdk = [ordered]@{ 'Microsoft.Windows.SDK.BuildTools.nuspec' = 'Microsoft.Windows.SDK.BuildTools.nuspec' }
foreach ($name in @('signtool.exe', 'signtool.exe.manifest',
    'mssign32.dll', 'wintrust.dll', 'wintrust.dll.ini', 'msisip.dll',
    'appxsip.dll', 'appxpackaging.dll', 'en-US/AppxPackaging.dll.mui', 'opcservices.dll',
    'Microsoft.Windows.Build.Signing.mssign32.dll.manifest',
    'Microsoft.Windows.Build.Signing.wintrust.dll.manifest',
    'Microsoft.Windows.Build.Appx.AppxSip.dll.manifest',
    'Microsoft.Windows.Build.Appx.AppxPackaging.dll.manifest',
    'Microsoft.Windows.Build.Appx.OpcServices.dll.manifest')) {
    $sdk["$files64/$name"] = "$files64/$name"
}
$packages = @(
    @{
        Id = 'microsoft.windows.wdk.x64'
        Aliases = @('wdk.zip','wdk.nupkg')
        Hash = 'c393d03dfb640b5c92f546b32f6770ef68cd3aaf691956e7d66d8e2c28a1b55e'
        Files = $wdk
    },
    @{
        Id = 'microsoft.windows.sdk.buildtools'
        Aliases = @('sdk-tools.nupkg','sdk-tools.zip')
        Hash = '0fe1f6a5e83781e72a6506c94aed73f17897e0ac4421aedd13560baddd228586'
        Files = $sdk
    }
)

function Save-TouchPtpPackage([string]$Uri,[string]$Path) {
    Write-Host "Downloading $Uri"
    # Suppress the per-buffer progress bar in Windows PowerShell 5.1.
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest -UseBasicParsing -Uri $Uri -OutFile $Path -TimeoutSec 300
}

function Expand-TouchPtpPackage([string]$Path,[hashtable]$Spec,[string]$Root) {
    # Hold a read-only share throughout hashing and extraction on Windows.
    $stream = [System.IO.File]::OpenRead($Path)
    try {
        $hash = [System.Security.Cryptography.SHA256]::Create()
        try { $actual = [BitConverter]::ToString($hash.ComputeHash($stream)).Replace('-','') }
        finally { $hash.Dispose() }
        if ($actual -ne $Spec.Hash) {
            throw "SHA-256 mismatch for $Path. Expected $($Spec.Hash), received $actual."
        }
        Write-Host "Verified $($Spec.Id) $version  SHA-256 $actual"
        $zip = [System.IO.Compression.ZipFile]::OpenRead($Path)
        try {
            $count = 0
            foreach ($entry in $zip.Entries) {
                # This WDK package includes c/tools//10.0.26100.0/... entries.
                # Output paths always come from our fixed list, never the archive.
                $key = $entry.FullName -replace '[\\/]+','/'
                if (-not $Spec.Files.Contains($key)) { continue }
                $file = [System.IO.Path]::Combine($Root,$Spec.Files[$key])
                $null = [System.IO.Directory]::CreateDirectory([System.IO.Path]::GetDirectoryName($file))
                [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry,$file,$false)
                $count++
            }
            if ($count -ne $Spec.Files.Count) { throw "Incomplete tool files in $Path." }
        }
        finally { $zip.Dispose() }
    }
    finally { $stream.Dispose() }
}

$working = $null
try {
    if ($PSCmdlet.ParameterSetName -eq 'Online' -and -not $Download) {
        throw 'Choose -Download or provide -OfflineFolder.'
    }
    if ([System.IO.Path]::DirectorySeparatorChar -eq '\') {
        if ($Destination -notmatch '^[A-Za-z]:[\\/]') { throw 'Destination must be an absolute local path.' }
    } elseif (-not [System.IO.Path]::IsPathRooted($Destination)) {
        throw 'Destination must be an absolute local path.'
    }
    $Destination = [System.IO.Path]::GetFullPath($Destination).TrimEnd([char[]]'\/')
    if (-not $Destination -or (Test-Path -LiteralPath $Destination)) {
        throw 'Destination must be a new directory.'
    }
    if (-not $Download) {
        $folder = Get-Item -LiteralPath $OfflineFolder -Force
        if (-not ($folder -is [System.IO.DirectoryInfo])) { throw 'OfflineFolder must be a directory.' }
    }
    Write-Host "Microsoft WDK and SDK $version require acceptance of the Microsoft license terms."
    Write-Host "WDK  https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/$version/License"
    Write-Host 'SDK  https://aka.ms/WinSDKLicenseURL'
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $parent = [System.IO.Path]::GetDirectoryName($Destination)
    $tmp = [System.IO.Path]::Combine($parent,'tools-' + [Guid]::NewGuid().ToString('N').Substring(0,12))
    if (Test-Path -LiteralPath $tmp) { throw 'Staging path already exists.' }
    $working = [System.IO.Directory]::CreateDirectory($tmp).FullName
    foreach ($spec in $packages) {
        $filename = "$($spec.Id).$version.nupkg"
        if ($Download) {
            $path = [System.IO.Path]::Combine($working,$filename)
            Save-TouchPtpPackage "https://api.nuget.org/v3-flatcontainer/$($spec.Id)/$version/$filename" $path
        } else {
            $path = $null
            foreach ($name in (@($filename) + $spec.Aliases)) {
                $candidate = [System.IO.Path]::Combine($folder.FullName,$name)
                if ([System.IO.File]::Exists($candidate)) { $path = $candidate; break }
            }
            if (-not $path) { throw "Missing $filename (or $($spec.Aliases[0])) in $OfflineFolder." }
        }
        Expand-TouchPtpPackage $path $spec $working
        if ($Download) { [System.IO.File]::Delete($path) }
    }
    [System.IO.Directory]::Move($working,$Destination)
    $working = $null
    Write-Host "Packaging tools ready  $Destination"
}
catch {
    [Console]::Error.WriteLine('Tool preparation failed. ' + $_.Exception.Message)
    exit 1
}
finally {
    if ($working -and [System.IO.Directory]::Exists($working)) {
        [System.IO.Directory]::Delete($working,$true)
    }
}
exit 0
