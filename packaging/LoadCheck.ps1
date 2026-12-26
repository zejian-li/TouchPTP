# Dot-source only from the verified setup. Only the dedicated, demand-start
# test service is managed here. No HID service or PnP registration is used.
function Initialize-LoadApi {
    if('TouchPTPLab.PortableProbe06' -as [type]){return}
    Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Threading;
namespace TouchPTPLab {
    public static class PortableProbe06 {
        const string Name="TouchPTPPortableLoadTest";
        const uint Connect=1, Create=2, Status=4, Start=16, Stop=32, Delete=0x10000;
        const uint Stopped=1, Running=4;
        [StructLayout(LayoutKind.Sequential)]
        struct ServiceStatus {
            public uint Type, State, Accepted, Exit, Detail, Checkpoint, Hint;
        }
        [DllImport("advapi32.dll", ExactSpelling=true, SetLastError=true, CharSet=CharSet.Unicode)]
        static extern IntPtr OpenSCManagerW(string host,string db,uint access);
        [DllImport("advapi32.dll", ExactSpelling=true, SetLastError=true, CharSet=CharSet.Unicode)]
        static extern IntPtr CreateServiceW(IntPtr m,string name,string display,uint access,
            uint type,uint start,uint error,string path,string group,IntPtr tag,string deps,string user,string password);
        [DllImport("advapi32.dll", ExactSpelling=true, SetLastError=true, CharSet=CharSet.Unicode)]
        static extern IntPtr OpenServiceW(IntPtr m,string name,uint access);
        [DllImport("advapi32.dll", ExactSpelling=true, SetLastError=true)]
        static extern bool CloseServiceHandle(IntPtr h);
        [DllImport("advapi32.dll", ExactSpelling=true, SetLastError=true)]
        static extern bool QueryServiceStatus(IntPtr h,out ServiceStatus s);
        [DllImport("advapi32.dll", ExactSpelling=true, SetLastError=true)]
        static extern bool StartServiceW(IntPtr h,uint argc,IntPtr argv);
        [DllImport("advapi32.dll", ExactSpelling=true, SetLastError=true)]
        static extern bool ControlService(IntPtr h,uint code,out ServiceStatus s);
        [DllImport("advapi32.dll", ExactSpelling=true, SetLastError=true)]
        static extern bool DeleteService(IntPtr h);

        static Exception Failure(string step,int code) {
            return new InvalidOperationException(step+" failed, Win32 "+code+" ("+new Win32Exception(code).Message+").");
        }
        static IntPtr Manager(uint rights) {
            IntPtr m=OpenSCManagerW(null,null,rights);
            if(m==IntPtr.Zero) throw Failure("OpenSCManager",Marshal.GetLastWin32Error());
            return m;
        }
        static IntPtr Existing(IntPtr m,uint rights) {
            IntPtr s=OpenServiceW(m,Name,rights);
            if(s==IntPtr.Zero){
                int e=Marshal.GetLastWin32Error();
                if(e!=1060) throw Failure("OpenService",e);
            }
            return s;
        }
        static uint State(IntPtr s) {
            ServiceStatus info;
            if(!QueryServiceStatus(s,out info)) throw Failure("QueryServiceStatus",Marshal.GetLastWin32Error());
            if(info.Type!=1) throw new InvalidOperationException("Unexpected test service type.");
            return info.State;
        }
        static void WaitFor(IntPtr s,uint wanted) {
            for(int i=0;i<80;i++) {
                if(State(s)==wanted) return;
                Thread.Sleep(125);
            }
            throw new TimeoutException("Timed out waiting for test driver state "+wanted+".");
        }
        public static bool Exists() {
            IntPtr m=Manager(Connect);
            try {
                IntPtr s=Existing(m,Status);
                if(s==IntPtr.Zero) return false;
                CloseServiceHandle(s);
                return true;
            } finally { CloseServiceHandle(m); }
        }
        static void RemoveOwn(IntPtr s) {
            uint state=State(s);
            if(state!=Stopped) {
                if(state!=3) {
                    ServiceStatus info;
                    if(!ControlService(s,1,out info)){
                        int e=Marshal.GetLastWin32Error();
                        if(e!=1062) throw Failure("Test driver stop",e);
                    }
                }
                WaitFor(s,Stopped);
            }
            if(!DeleteService(s)) throw Failure("DeleteService",Marshal.GetLastWin32Error());
        }
        static void ConfirmGone(IntPtr m) {
            for(int i=0;i<50;i++){
                IntPtr other=OpenServiceW(m,Name,Status);
                if(other==IntPtr.Zero){
                    int e=Marshal.GetLastWin32Error();
                    if(e==1060) return;
                    if(e!=1072) throw Failure("Checking service deletion",e);
                } else CloseServiceHandle(other);
                Thread.Sleep(100);
            }
            throw new TimeoutException("Temporary service is still registered. Run Remove after restart.");
        }

        // The script checks the exact signed bytes before this call.
        public static void Run() {
            string path=System.IO.Path.Combine(Environment.SystemDirectory,"drivers",Name+".sys");
            if(path.IndexOf(' ')>=0) throw new InvalidOperationException("Unsupported Windows system directory.");
            IntPtr m=Manager(Connect|Create);
            try {
                IntPtr s=CreateServiceW(m,Name,"TouchPTP Portable 0.6.0 load test",Status|Start|Stop|Delete,
                                       1,3,1,path,null,IntPtr.Zero,null,null,null);
                if(s==IntPtr.Zero) throw Failure("CreateService",Marshal.GetLastWin32Error());
                try {
                    if(!StartServiceW(s,0,IntPtr.Zero)) throw Failure("Test driver start",Marshal.GetLastWin32Error());
                    WaitFor(s,Running);
                } finally {
                    try { RemoveOwn(s); }
                    finally { CloseServiceHandle(s); }
                    ConfirmGone(m);
                }
            } finally { CloseServiceHandle(m); }
        }

        // Only used after an interrupted trial and a second ownership check.
        public static void FinishCleanup() {
            IntPtr m=Manager(Connect);
            try {
                IntPtr s=Existing(m,Status|Stop|Delete);
                if(s==IntPtr.Zero) return;
                try { RemoveOwn(s); } finally { CloseServiceHandle(s); }
                ConfirmGone(m);
            } finally { CloseServiceHandle(m); }
        }
    }
}
'@
}

function Assert-ProbeAbsent {
    Initialize-LoadApi
    if([TouchPTPLab.PortableProbe06]::Exists() -or (Test-Path -LiteralPath $probePath) -or (Test-Path -LiteralPath $probeWork)){
        throw 'A temporary load test or cleanup is pending. Check which release owns the pending probe, then run Remove with that matching installer.'
    }
}

function Clear-ProbeWork([switch]$Interrupted) {
    if(!(Test-Path -LiteralPath $probeWork)){return}
    Assert-PlainPath $probeWork
    $pending=Get-Content -Raw -LiteralPath $probeWork -Encoding UTF8 | ConvertFrom-Json
    $r=Read-SigningRecord
    if(!$r -or $pending.Thumb -ne $r.Thumbprint -or $pending.Sys -notmatch '^[A-F0-9]{64}$'){
        throw 'Manual review required for the incomplete load test.'
    }
    Initialize-LoadApi
    $exists=[TouchPTPLab.PortableProbe06]::Exists()
    if(Test-Path -LiteralPath $probePath){
        Assert-PlainPath $probePath
        if((Get-FileHash -LiteralPath $probePath -Algorithm SHA256).Hash -ne $pending.Sys){
            throw 'Temporary driver file changed. No automatic changes.'
        }
        if($exists){
            if(!$Interrupted){throw 'Service cleanup was incomplete. Run Remove.'}
            $s=Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\TouchPTPPortableLoadTest'
            $paths=@($probePath,('\??\'+$probePath),'\SystemRoot\System32\drivers\TouchPTPPortableLoadTest.sys','System32\drivers\TouchPTPPortableLoadTest.sys')
            if($s.Type -ne 1 -or $s.Start -ne 3 -or $s.DisplayName -ne 'TouchPTP Portable 0.6.0 load test' -or
                $paths -notcontains $s.ImagePath.Trim('"')){throw 'The service registration differs from the lab record. No changes.'}
            [TouchPTPLab.PortableProbe06]::FinishCleanup()
        }
        if([TouchPTPLab.PortableProbe06]::Exists()){throw 'Temporary service is still present.'}
        [IO.File]::Delete($probePath)
    }elseif($exists){throw 'The temporary service has no corresponding test file. Stop for inspection.'}
    Remove-Item -LiteralPath $probeWork
}

function Invoke-LoadTest($Package) {
    Assert-ProbeAbsent
    $image=Join-Path $Package.Directory 'TouchPTPPortable.sys'
    [ordered]@{Thumb=$Package.Thumb;Sys=$Package.Sys} | ConvertTo-Json |
        Out-File -LiteralPath $probeWork -Encoding UTF8 -NoClobber
    try {
        # The destination has no user-writable path components. Never replace
        # an existing service or driver file. No INF is staged by this test.
        [IO.File]::Copy($image,$probePath,$false)
        if((Get-FileHash -LiteralPath $probePath -Algorithm SHA256).Hash -ne $Package.Sys){
            throw 'Temporary copy did not match the signed driver.'
        }
        [TouchPTPLab.PortableProbe06]::Run()
    } finally {Clear-ProbeWork}
    Assert-ProbeAbsent
}
