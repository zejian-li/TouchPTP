# Test only the bundled setup selector and dispatch logic. No live SetupAPI,
# driver, certificate store, controller, changes to Program Files or elevation.
# Run on Windows PowerShell 5.1 or pwsh with the path to the unpacked folder.
[CmdletBinding()]
param([Parameter(Mandatory,Position=0)][string]$Package)
Set-StrictMode -Version 3.0
$ErrorActionPreference='Stop'
$root=(Resolve-Path -LiteralPath $Package).Path
$s=Get-Content -LiteralPath (Join-Path $root 'Setup.ps1') -Raw
function Check([bool]$Pass,[string]$Why){ if(!$Pass){throw $Why} }
function Deny([scriptblock]$Command,[string]$Why){
    $failed=$false
    try { $null=& $Command } catch {
        if($_.Exception.Message -notlike "*$Why*"){throw}
        $failed=$true
    }
    Check $failed "Expected rejection for $Why"
}
$errors=$null
$ast=[System.Management.Automation.Language.Parser]::ParseInput($s,[ref]$null,[ref]$errors)
if($errors){throw $errors[0]}
foreach($item in $ast.EndBlock.Statements){
    if(($item -is [Management.Automation.Language.FunctionDefinitionAst] -and
        $item.Name -in 'Select-TouchTarget','Get-LabTarget','Assert-LocalItem','Get-VerifiedFile','Invoke-Step','Get-LiveTarget') -or
       ($item -is [Management.Automation.Language.AssignmentStatementAst] -and
        $item.Left.Extent.Text -in '$profiles','$files')){
        Invoke-Expression $item.Extent.Text
    }
}
foreach($entry in $files.Keys){$null=Get-VerifiedFile $entry}
Deny {Get-VerifiedFile '../invalid'} 'Unknown package'
$touch='HID_DEVICE_UP:000D_U:0004'
function New-Node([string[]]$Ids,[string[]]$Other=@(),[string]$State='OK'){
    [pscustomobject]@{InstanceId='HID\sample';Hardware=$Ids;Compatible=$Other;Status=$State}
}
$pen=New-Node @('HID\VEN_WCOM&DEV_511A&Col04','HID_DEVICE_UP:000D_U:0002')
$pad=New-Node @('HID\VID_17EF&PID_60B5&MI_02&Col03','HID_DEVICE_UP:000D_U:0005')
$x1='HID\VEN_WCOM&DEV_511A&Col01'
$z13='HID\VEN_ELAN&DEV_9008&Col01'
$first=New-Node @($x1,$touch)
$second=New-Node @($z13.ToLowerInvariant()) @($touch)
function Select-Mock([object[]]$List){Select-TouchTarget -Nodes $List -Table $profiles}
Check ((Select-Mock @($first,$pen,$pad)).Key -eq 'X1') 'X1 selection'
Check ((Select-Mock @($second,$pen,$pad)).Key -eq 'Z13') 'Z13 selection'
Deny {Select-Mock @()} '0 present'
Deny {Select-Mock @($first,$second)} '2 present'
Deny {Select-Mock @($pen,$pad)} '0 present'
Deny {Select-Mock @((New-Node @($touch,'HID\UNKNOWN')))} 'Unreviewed'
Deny {Select-Mock @((New-Node @($touch) @($x1)))} 'Unreviewed'
Deny {Select-Mock @((New-Node @($touch,$x1,$z13)))} 'Ambiguous'
Deny {Select-Mock @((New-Node @($touch,$x1) @() 'Device Manager code 39'))} 'Device Manager code 39'
Deny {Select-Mock @($first,(New-Node @($x1)))} 'same collection'
Deny {Select-Mock @($first,(New-Node @('HID\X') @($x1)))} 'same collection'
Deny {Select-Mock @($first,(New-Node @($z13)))} 'More than one'
Deny {Select-Mock @((New-Node @($touch,($x1+'0'))))} 'Unreviewed'
# Replace all side effects. An attempted pass through to a real installer
# would be a test bug, so only the methods listed above are imported.
$ElevatedWindow=$false
$windowsPS='forbidden'
function Test-Administrator {return $true}
function Get-CurrentTouchNodes {return $script:devices}
function Test-Profile([object]$Target){
    if($script:mismatch){throw 'simulated descriptor mismatch'}
    $null=Get-VerifiedFile ("Targets/"+$Target.Key+"/Driver/DirectCheck.exe")
}
function Invoke-Backend([object]$Target,[string]$Step){
    $script:steps+=($Target.Key+'-'+$Step)
    if($script:fault -eq $Step){throw 'simulated backend stop'}
}
function Invoke-ControllerSetup([string]$Step){$script:steps+=('app-'+$Step)}
function Run-Mock([string]$Step,[string]$Expected,[string]$Fail=''){
    $script:steps=@()
    $script:fault=$Fail
    if($Fail){Deny {Invoke-Step $Step} 'simulated backend stop'}else{Invoke-Step $Step}
    Check (($script:steps -join ',') -ceq $Expected) "Wrong sequence for $Step ($Fail)"
}
$script:mismatch=$false
$script:devices=@($first,$pad,$pen)
Run-Mock Detect ''
Run-Mock Finish 'X1-Probe,X1-Install,app-Install'
Run-Mock Finish 'X1-Probe' Probe
Run-Mock Finish 'X1-Probe,X1-Install' Install
$script:devices=@($second)
Run-Mock Sign 'Z13-Sign'
Run-Mock Finish 'Z13-Probe,Z13-Install,app-Install'
$script:mismatch=$true
$script:steps=@()
Deny {Invoke-Step Sign} 'simulated descriptor mismatch'
Deny {Invoke-Step Finish} 'simulated descriptor mismatch'
Check (!$script:steps.Count) 'Unverified hardware reached backend'
$lab=Join-Path ([IO.Path]::GetTempPath()) ('TouchPTP-test-'+[Guid]::NewGuid().ToString('N'))
try{
    $inputDir=Join-Path $lab 'LabInput'
    $null=[IO.Directory]::CreateDirectory($inputDir)
    $saved=Join-Path $inputDir 'TouchPTPPortable.inf'
    $script:devices=@()
    foreach($row in $profiles){
        $src=Get-VerifiedFile ("Targets/"+$row.Key+"/Driver/LabInput/TouchPTPPortable.inf")
        [IO.File]::Copy($src,$saved,$true)
        Run-Mock Remove ($row.Key+'-Remove')
        Run-Mock Discard ($row.Key+'-Discard')
        Run-Mock Status ($row.Key+'-Status')
    }
    [IO.File]::WriteAllText($saved,'unrelated')
    Deny {Invoke-Step Remove} 'No matching'
    Deny {Invoke-Step Discard} 'No matching'
} finally {
    if([IO.Directory]::Exists($lab)){[IO.Directory]::Delete($lab,$true)}
}
Write-Host 'PASS unified package pins, device selection, stop conditions, and recovery without a live device.'
