# Microsoft WDK.x64 and SDK.BuildTools 10.0.26100.6584.
# The list covers the two licenses/metadata files and the 22 tool files.
# This helper is dot sourced by setup. It changes no settings and runs no tools.
function Get-LabKitPins {
    return @{
        'Microsoft.Windows.SDK.BuildTools.nuspec' = '39F636C34BBCDAA7C5677263F5E0CC15A0A54DAF30EC7BFE97B18E3484883A36'
        'Tools/10.0.26100.0/x64/InfVerif.exe' = '859E311FC5FCDBC041750E50F3673258CBF90F46DBB170C27D7F9FC4F2AFDF3A'
        'WDK-LICENSE.txt' = '7F416D858BF2FA914CF35F84F83FCC04EDCDE94E08222F31ED77331AE273F2BA'
        'bin/10.0.26100.0/x64/Microsoft.Windows.Build.Appx.AppxPackaging.dll.manifest' = 'B50D228857D9CD6509854FEACDC153A78804BE4312BF699298DBF6A5BD846DDD'
        'bin/10.0.26100.0/x64/Microsoft.Windows.Build.Appx.AppxSip.dll.manifest' = 'BF9DADC2A05E46F479F8BDC4EBDA515682449CFE04794AFB9B8A9CF12EDF7F4E'
        'bin/10.0.26100.0/x64/Microsoft.Windows.Build.Appx.OpcServices.dll.manifest' = '7BABCE6A576B434C71B93797AC6968963A9C23FEEA56D8D45FAEEAA8175907EC'
        'bin/10.0.26100.0/x64/Microsoft.Windows.Build.Signing.mssign32.dll.manifest' = 'E0C65F5B5F5AE116ABBB566DC7DDF95B666FC9A7F327AFA67502100954D8D713'
        'bin/10.0.26100.0/x64/Microsoft.Windows.Build.Signing.wintrust.dll.manifest' = '9A6E1A316F4148EAACE69326F5F99A6A7AC4E9B58B5C22082F6603DD964BFAD9'
        'bin/10.0.26100.0/x64/appxpackaging.dll' = 'D9DFF81BB9BA675D63D23D0161AF8C86FCAA37CA4BF55CD6013942D655671EDF'
        'bin/10.0.26100.0/x64/appxsip.dll' = '750FB2431B83CA4CA99E990B1084F8E3837466E6319355746B0535B2CF338ACA'
        'bin/10.0.26100.0/x64/en-US/AppxPackaging.dll.mui' = '32149E782216BBDD49C7D054E4EAE91101BF5C0172923895DBC431CB92C40FA1'
        'bin/10.0.26100.0/x64/msisip.dll' = 'B2E10346D2A8AD0373802EF972501B558FAD590D8CC5356305B8FEF9685A4B1C'
        'bin/10.0.26100.0/x64/mssign32.dll' = '3F88B25F60F6A66C2C260675848FA440983D8C1F18B02AAB59070EF517B22E38'
        'bin/10.0.26100.0/x64/opcservices.dll' = 'DC6BD81203173FA2D122E93DF16E9B17BA30A10E590B956F33AADAD226939A81'
        'bin/10.0.26100.0/x64/signtool.exe' = '010B6A17FD7803E3FC74AF1F2E89BBD2BD225AAB5F3368F4ED7D7EA4A09EB287'
        'bin/10.0.26100.0/x64/signtool.exe.manifest' = 'C1A768E47B3D054EEE0D8AB9027EBA122A52BF6A058AE1C02E4DDCB96CF4B09F'
        'bin/10.0.26100.0/x64/wintrust.dll' = '91F65615E61CAAFBAF9B57EC1DCEF41F345F6683CFA5A3FF20BFFE32F0A42F03'
        'bin/10.0.26100.0/x64/wintrust.dll.ini' = 'CA458C3FF25D27A7C61674EE9547F13FC70C7208583CBFBA75CA39B4098FA21C'
        'bin/10.0.26100.0/x86/Inf2Cat.exe' = 'B594728D38B271979367ABC8060A971B8E42422738009BE126710B1F5DD0FCBC'
        'bin/10.0.26100.0/x86/Microsoft.UniversalStore.HardwareWorkflow.Cabinets.dll' = '0E6CFFC7B944B1357A7FEFE6FCE63221462CA06EAEF3D4CAD73ADC6D19F6B290'
        'bin/10.0.26100.0/x86/Microsoft.UniversalStore.HardwareWorkflow.Catalogs.dll' = '7117E47751B1847BB7689275877494A1E3F3F89CCBAABA0D8C5F129B33B897D5'
        'bin/10.0.26100.0/x86/Microsoft.UniversalStore.HardwareWorkflow.InfReader.dll' = 'EB390CE8B00FDE9240351DE0AD4220885E5F8C0F23ED9E49442DFBEE76C27753'
        'bin/10.0.26100.0/x86/Microsoft.UniversalStore.HardwareWorkflow.SubmissionBuilder.dll' = '3F3BFA00C54420BD5D4DB1E863B13A4029E0B4949C3504E13A9B412AE5842A18'
        'bin/10.0.26100.0/x86/WindowsProtectedFiles.xml' = 'B6DCF5D577C4EB96A63DBA8E8F952CC9A1B6E7C21C6C5784AEC82B261ABEC640'
    }
}

function Get-LabKitDirectory([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path)) { throw 'Empty kit path.' }
    $full = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)
    if ($full.StartsWith('\\')) { throw 'The kit must be local.' }
    $dir = [IO.DirectoryInfo]::new($full)
    for ($p = $dir; $null -ne $p; $p = $p.Parent) {
        if (!$p.Exists -or ($p.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Missing or redirected directory $($p.FullName)"
        }
    }
    return $dir
}

function Get-LabKitFiles([string]$Path) {
    $root = Get-LabKitDirectory $Path
    $pins = Get-LabKitPins
    $dirs = [Collections.Hashtable]::new([StringComparer]::OrdinalIgnoreCase)
    $found = [Collections.Hashtable]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($key in $pins.Keys) {
        $prefix = $key
        while ($prefix.Contains('/')) {
            $prefix = $prefix.Substring(0,$prefix.LastIndexOf('/'))
            $dirs[$prefix] = $true
        }
    }
    # Walk one level at a time so an unexpected junction cannot be traversed.
    $offset = $root.FullName.TrimEnd([IO.Path]::DirectorySeparatorChar).Length + 1
    $todo = [Collections.Stack]::new()
    $todo.Push($root)
    while ($todo.Count -gt 0) {
        $current = $todo.Pop()
        foreach ($item in $current.GetFileSystemInfos()) {
            $name = $item.FullName.Substring($offset).Replace([IO.Path]::DirectorySeparatorChar,[char]'/')
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Link in kit at $name" }
            if ($item -is [IO.DirectoryInfo]) {
                if (!$dirs.ContainsKey($name)) { throw "Unexpected or duplicate kit directory $name" }
                $dirs.Remove($name)
                $todo.Push($item)
                continue
            }
            if ($item -isnot [IO.FileInfo] -or !$pins.ContainsKey($name) -or $found.ContainsKey($name)) {
                throw "Unexpected or duplicate kit file $name"
            }
            $hash = (Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256 -ErrorAction Stop).Hash
            if ($hash -ne $pins[$name]) { throw "Kit file hash mismatch for $name" }
            $found[$name] = $item.FullName
        }
    }
    if ($found.Count -ne $pins.Count -or $dirs.Count) { throw 'Incomplete kit.' }
    return $found
}

function Test-LabKit([string]$Path) {
    try {
        $null = Get-LabKitFiles $Path
        return $true
    } catch { return $false }
}

function Copy-LabKit([string]$Source,[string]$Destination) {
    if ([string]::IsNullOrWhiteSpace($Destination)) { throw 'Empty kit destination.' }
    $files = Get-LabKitFiles $Source
    $target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
    if ([IO.Directory]::Exists($target) -or [IO.File]::Exists($target)) { throw 'Kit destination must be new.' }
    $parent = Get-LabKitDirectory ([IO.Path]::GetDirectoryName($target))
    $sourceRoot = (Get-LabKitDirectory $Source).FullName.TrimEnd([IO.Path]::DirectorySeparatorChar)
    if ($target.StartsWith($sourceRoot + [IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)) {
        throw 'Cannot copy the kit into itself.'
    }
    # Parent is the protected application folder. Publish by same-volume rename.
    $stage = [IO.Path]::Combine($parent.FullName,'kit-' + [Guid]::NewGuid().ToString('N'))
    if ([IO.Directory]::Exists($stage) -or [IO.File]::Exists($stage)) { throw 'Staging path occupied.' }
    $null = [IO.Directory]::CreateDirectory($stage)
    try {
        foreach ($name in (Get-LabKitPins).Keys) {
            $dest = [IO.Path]::Combine($stage,$name)
            $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest))
            # Only copy the verified main data stream under its canonical name.
            $reader = [IO.File]::OpenRead($files[$name])
            try {
                $writer = [IO.File]::Open($dest,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
                try { $reader.CopyTo($writer) } finally { $writer.Dispose() }
            } finally { $reader.Dispose() }
        }
        $null = Get-LabKitFiles $stage
        [IO.Directory]::Move($stage,$target)
        $stage = $null
        $null = Get-LabKitFiles $target
    } finally {
        if ($stage -and [IO.Directory]::Exists($stage)) { [IO.Directory]::Delete($stage,$true) }
    }
}
