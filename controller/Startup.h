#pragma once
// Explicit, per-user opt-in. The caller initializes COM on a worker thread.
// The logon task starts the controller in direct mode and holds no credentials.
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <shlobj.h>
#include <taskschd.h>
#include <aclapi.h>
#include <sddl.h>
#include <wchar.h>

namespace PortableStartup {
namespace detail {
constexpr wchar_t label[]=L"TouchPTP Portable - Start the controller in the notification area at sign-in.";
constexpr wchar_t arguments[]=L"--tray";
constexpr HRESULT collision=MAKE_HRESULT(SEVERITY_ERROR,FACILITY_WIN32,ERROR_ALREADY_EXISTS);
#define TP_STARTUP_TRY(call) do { HRESULT startupResult=(call); if(FAILED(startupResult)) return startupResult; } while(0)

template<class T> struct Com {
    T* p=nullptr;
    T* operator->() const {return p;}
    Com()=default;
    Com(const Com&)=delete;
    ~Com(){if(p) p->Release();}
};
struct String {
    BSTR p;
    explicit String(const wchar_t* s=nullptr):p(s ? SysAllocString(s) : nullptr){}
    String(const String&)=delete;
    ~String(){SysFreeString(p);}
    bool equals(const wchar_t* s) const {
        return p && SysStringLen(p)==wcslen(s) &&
            CompareStringOrdinal(p,-1,s,-1,TRUE)==CSTR_EQUAL;
    }
};
struct Handle {
    HANDLE p=nullptr;
    Handle()=default;
    Handle(const Handle&)=delete;
    ~Handle(){if(p && p!=INVALID_HANDLE_VALUE) CloseHandle(p);}
};

inline HRESULT lastFailure() {
    const DWORD code=GetLastError();
    return code ? HRESULT_FROM_WIN32(code) : E_FAIL;
}
inline bool trusted(PSID sid,PSID installer) {
    return sid && IsValidSid(sid) && (IsWellKnownSid(sid,WinBuiltinAdministratorsSid) ||
        IsWellKnownSid(sid,WinLocalSystemSid) || EqualSid(sid,installer));
}
inline bool protectedAcl(PSID owner,PACL acl) {
    PSID ti=nullptr;
    if(!acl || !IsValidAcl(acl) ||
        !ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464",&ti))
        return false;
    bool safe=trusted(owner,ti);
    for(DWORD i=0;safe && i<acl->AceCount;++i) {
        void* raw=nullptr;
        if(!GetAce(acl,i,&raw)) {safe=false;break;}
        const auto ace=static_cast<ACCESS_ALLOWED_ACE*>(raw);
        if(ace->Header.AceFlags&INHERIT_ONLY_ACE) continue;
        if(ace->Header.AceType==ACCESS_DENIED_ACE_TYPE) continue;
        if(ace->Header.AceType!=ACCESS_ALLOWED_ACE_TYPE) {safe=false;break;}
        constexpr DWORD writes=GENERIC_ALL|GENERIC_WRITE|WRITE_DAC|WRITE_OWNER|DELETE|
            FILE_WRITE_DATA|FILE_APPEND_DATA|FILE_WRITE_ATTRIBUTES|FILE_WRITE_EA|FILE_DELETE_CHILD;
        if((ace->Mask&writes) && !trusted(&ace->SidStart,ti)) safe=false;
    }
    LocalFree(ti);
    return safe;
}
// Keep both files pinned against rename for the duration of a registration.
// Only the two deployment objects have an application-specific ACL policy.
inline HRESULT pin(const wchar_t* path,bool directory,Handle& file) {
    file.p=CreateFileW(path,READ_CONTROL|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file.p==INVALID_HANDLE_VALUE) return lastFailure();
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(file.p,&info)) return lastFailure();
    if((info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) ||
        (((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0)!=directory) ||
        (!directory && info.nNumberOfLinks!=1)) return E_ACCESSDENIED;
    PSID owner=nullptr;
    PACL acl=nullptr;
    PSECURITY_DESCRIPTOR sd=nullptr;
    DWORD error=GetSecurityInfo(file.p,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,
                                &owner,nullptr,&acl,nullptr,&sd);
    if(error!=ERROR_SUCCESS) return HRESULT_FROM_WIN32(error);
    const bool safe=protectedAcl(owner,acl);
    LocalFree(sd);
    return safe ? S_OK : E_ACCESSDENIED;
}
struct User {
    alignas(TOKEN_USER) BYTE bytes[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]{};
    PSID sid() const {return reinterpret_cast<const TOKEN_USER*>(bytes)->User.Sid;}
    HRESULT read(HANDLE process) {
        Handle token;
        DWORD n=0;
        if(!OpenProcessToken(process,TOKEN_QUERY,&token.p) ||
            !GetTokenInformation(token.p,TokenUser,bytes,sizeof(bytes),&n)) return lastFailure();
        return IsValidSid(sid()) ? S_OK : E_FAIL;
    }
    // Scheduler may return either the supplied SID or its resolved account name.
    bool matches(const String& account,const String& originalSid) const {
        if(account.equals(originalSid.p)) return true;
        if(!account.p || !*account.p || SysStringLen(account.p)!=wcslen(account.p) ||
            *account.p==L'\\') return false;
        alignas(SID) BYTE other[SECURITY_MAX_SID_SIZE]{};
        wchar_t domain[256]{};
        DWORD size=sizeof(other),length=256;
        SID_NAME_USE kind{};
        return LookupAccountNameW(nullptr,account.p,other,&size,domain,&length,&kind) &&
            kind==SidTypeUser && EqualSid(other,sid());
    }
};
struct Setup {
    Handle appFile,appFolder;
    wchar_t folder[MAX_PATH]{},exe[MAX_PATH]{};
    User user;
    String sid,name;
    Com<ITaskService> scheduler;
    Com<ITaskFolder> root;

    HRESULT checkPath() {
        PWSTR pf=nullptr;
        TP_STARTUP_TRY(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64,KF_FLAG_DEFAULT,nullptr,&pf));
        const int length=swprintf(folder,MAX_PATH,L"%ls\\TouchPTPPortable",pf);
        CoTaskMemFree(pf);
        if(length<4 || length>=MAX_PATH || folder[1]!=L':' || folder[2]!=L'\\' ||
            wcschr(folder,L'%')) return E_ACCESSDENIED;
        wchar_t volume[]={folder[0],L':',L'\\',0};
        if(GetDriveTypeW(volume)!=DRIVE_FIXED) return E_ACCESSDENIED;
        for(wchar_t* split=folder+3;*split;++split) {
            if(*split!=L'\\') continue;
            *split=0;
            DWORD attr=GetFileAttributesW(folder);
            *split=L'\\';
            if(attr==INVALID_FILE_ATTRIBUTES || (attr&FILE_ATTRIBUTE_REPARSE_POINT)) return E_ACCESSDENIED;
        }
        const int n=swprintf(exe,MAX_PATH,L"%ls\\TouchPTPPortable.exe",folder);
        if(n<0 || n>=MAX_PATH) return E_ACCESSDENIED;
        wchar_t actual[MAX_PATH]{};
        if(GetModuleFileNameW(nullptr,actual,MAX_PATH)!=static_cast<DWORD>(n) ||
            CompareStringOrdinal(exe,-1,actual,-1,TRUE)!=CSTR_EQUAL) return E_ACCESSDENIED;
        TP_STARTUP_TRY(pin(folder,true,appFolder));
        return pin(exe,false,appFile);
    }
    HRESULT connect(bool writing) {
        TP_STARTUP_TRY(checkPath());
        DWORD n=SECURITY_MAX_SID_SIZE;
        alignas(SID) BYTE admin[SECURITY_MAX_SID_SIZE]{};
        BOOL elevated=FALSE;
        if(!CreateWellKnownSid(WinBuiltinAdministratorsSid,nullptr,admin,&n) ||
            !CheckTokenMembership(nullptr,admin,&elevated) || !elevated) return E_ACCESSDENIED;
        DWORD session=0;
        if(!ProcessIdToSessionId(GetCurrentProcessId(),&session) ||
            session!=WTSGetActiveConsoleSessionId()) return E_ACCESSDENIED;
        TP_STARTUP_TRY(user.read(GetCurrentProcess()));
        // Prevent over-the-shoulder elevation from scheduling the wrong user's app.
        HWND shell=GetShellWindow();
        if(shell || writing) {
            DWORD pid=0;
            if(!shell || !GetWindowThreadProcessId(shell,&pid)) return E_ACCESSDENIED;
            Handle process;
            process.p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
            if(!process.p) return lastFailure();
            User desktop;
            TP_STARTUP_TRY(desktop.read(process.p));
            if(!EqualSid(user.sid(),desktop.sid())) return E_ACCESSDENIED;
        }
        LPWSTR text=nullptr;
        if(!ConvertSidToStringSidW(user.sid(),&text)) return lastFailure();
        sid.p=SysAllocString(text);
        LocalFree(text);
        if(!sid.p) return E_OUTOFMEMORY;
        wchar_t taskName[256]{};
        const int len=swprintf(taskName,256,L"TouchPTPPortable-%ls",sid.p);
        if(len<=0 || len>=256) return E_INVALIDARG;
        name.p=SysAllocString(taskName);
        String slash(L"\\");
        if(!name.p || !slash.p) return E_OUTOFMEMORY;
        TP_STARTUP_TRY(CoCreateInstance(__uuidof(TaskScheduler),nullptr,CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&scheduler.p)));
        VARIANT empty{};
        TP_STARTUP_TRY(scheduler->Connect(empty,empty,empty,empty));
        return scheduler->GetFolder(slash.p,&root.p);
    }
    HRESULT inspect(Com<IRegisteredTask>& task,bool& enabled) {
        enabled=false;
        HRESULT status=root->GetTask(name.p,&task.p);
        if(status==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) return S_FALSE;
        if(FAILED(status)) return status;
        if(!task.p) return E_UNEXPECTED;
        Com<ITaskDefinition> definition;
        Com<IRegistrationInfo> metadata;
        TP_STARTUP_TRY(task->get_Definition(&definition.p));
        TP_STARTUP_TRY(definition->get_RegistrationInfo(&metadata.p));
        String description;
        TP_STARTUP_TRY(metadata->get_Description(&description.p));
        if(!description.equals(label)) return collision;
        Com<IPrincipal> principal;
        TP_STARTUP_TRY(definition->get_Principal(&principal.p));
        String who;
        TASK_LOGON_TYPE type{};
        TASK_RUNLEVEL_TYPE level{};
        TP_STARTUP_TRY(principal->get_UserId(&who.p));
        TP_STARTUP_TRY(principal->get_LogonType(&type));
        TP_STARTUP_TRY(principal->get_RunLevel(&level));
        if(!user.matches(who,sid) || type!=TASK_LOGON_INTERACTIVE_TOKEN ||
            level!=TASK_RUNLEVEL_HIGHEST) return collision;
        Com<IActionCollection> actions;
        Com<IAction> action;
        Com<IExecAction> exec;
        LONG count=0;
        TP_STARTUP_TRY(definition->get_Actions(&actions.p));
        TP_STARTUP_TRY(actions->get_Count(&count));
        if(count!=1) return collision;
        TP_STARTUP_TRY(actions->get_Item(1,&action.p));
        TP_STARTUP_TRY(action->QueryInterface(IID_PPV_ARGS(&exec.p)));
        String path,args,work;
        TP_STARTUP_TRY(exec->get_Path(&path.p));
        TP_STARTUP_TRY(exec->get_Arguments(&args.p));
        TP_STARTUP_TRY(exec->get_WorkingDirectory(&work.p));
        if(!path.equals(exe) || !args.equals(arguments) || !work.equals(folder)) return collision;
        Com<ITriggerCollection> triggers;
        Com<ITrigger> trigger;
        Com<ILogonTrigger> login;
        TP_STARTUP_TRY(definition->get_Triggers(&triggers.p));
        TP_STARTUP_TRY(triggers->get_Count(&count));
        if(count!=1) return collision;
        TP_STARTUP_TRY(triggers->get_Item(1,&trigger.p));
        TP_STARTUP_TRY(trigger->QueryInterface(IID_PPV_ARGS(&login.p)));
        String onUser;
        TP_STARTUP_TRY(login->get_UserId(&onUser.p));
        if(!user.matches(onUser,sid)) return collision;
        VARIANT_BOOL active=VARIANT_FALSE;
        TP_STARTUP_TRY(task->get_Enabled(&active));
        enabled=active!=VARIANT_FALSE;
        return S_OK;
    }
    HRESULT create() {
        String desc(label),path(exe),args(arguments),work(folder),limit(L"PT0S"),delay(L"PT5S");
        if(!desc.p || !path.p || !args.p || !work.p || !limit.p || !delay.p) return E_OUTOFMEMORY;
        Com<ITaskDefinition> definition;
        Com<IRegistrationInfo> metadata;
        TP_STARTUP_TRY(scheduler->NewTask(0,&definition.p));
        TP_STARTUP_TRY(definition->get_RegistrationInfo(&metadata.p));
        TP_STARTUP_TRY(metadata->put_Description(desc.p));
        Com<IPrincipal> principal;
        TP_STARTUP_TRY(definition->get_Principal(&principal.p));
        TP_STARTUP_TRY(principal->put_UserId(sid.p));
        TP_STARTUP_TRY(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN));
        TP_STARTUP_TRY(principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST));
        Com<ITaskSettings> settings;
        TP_STARTUP_TRY(definition->get_Settings(&settings.p));
        TP_STARTUP_TRY(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE));
        TP_STARTUP_TRY(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE));
        TP_STARTUP_TRY(settings->put_ExecutionTimeLimit(limit.p));
        TP_STARTUP_TRY(settings->put_AllowDemandStart(VARIANT_FALSE));
        TP_STARTUP_TRY(settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW));
        TP_STARTUP_TRY(settings->put_Enabled(VARIANT_TRUE));
        Com<ITriggerCollection> triggers;
        Com<ITrigger> trigger;
        Com<ILogonTrigger> login;
        TP_STARTUP_TRY(definition->get_Triggers(&triggers.p));
        TP_STARTUP_TRY(triggers->Create(TASK_TRIGGER_LOGON,&trigger.p));
        TP_STARTUP_TRY(trigger->QueryInterface(IID_PPV_ARGS(&login.p)));
        TP_STARTUP_TRY(login->put_UserId(sid.p));
        TP_STARTUP_TRY(login->put_Delay(delay.p));
        TP_STARTUP_TRY(login->put_Enabled(VARIANT_TRUE));
        Com<IActionCollection> actions;
        Com<IAction> action;
        Com<IExecAction> exec;
        TP_STARTUP_TRY(definition->get_Actions(&actions.p));
        TP_STARTUP_TRY(actions->Create(TASK_ACTION_EXEC,&action.p));
        TP_STARTUP_TRY(action->QueryInterface(IID_PPV_ARGS(&exec.p)));
        TP_STARTUP_TRY(exec->put_Path(path.p));
        TP_STARTUP_TRY(exec->put_Arguments(args.p));
        TP_STARTUP_TRY(exec->put_WorkingDirectory(work.p));
        VARIANT empty{},account{};
        V_VT(&account)=VT_BSTR;
        V_BSTR(&account)=sid.p; // borrowed until the synchronous call returns
        Com<IRegisteredTask> created;
        return root->RegisterTaskDefinition(name.p,definition.p,TASK_CREATE,account,empty,
                                     TASK_LOGON_INTERACTIVE_TOKEN,empty,&created.p);
    }
};
#undef TP_STARTUP_TRY
} // namespace detail

inline HRESULT Query(bool& enabled) {
    enabled=false;
    detail::Setup setup;
    HRESULT hr=setup.connect(false);
    if(FAILED(hr)) return hr;
    detail::Com<IRegisteredTask> task;
    hr=setup.inspect(task,enabled);
    return hr==S_FALSE ? S_OK : hr;
}

inline HRESULT Set(bool enable) {
    detail::Setup setup;
    HRESULT hr=setup.connect(true);
    if(FAILED(hr)) return hr;
    detail::Com<IRegisteredTask> task;
    bool active=false;
    hr=setup.inspect(task,active);
    if(FAILED(hr)) return hr;
    if(hr==S_FALSE) {
        if(!enable) return S_OK;
        hr=setup.create();
    } else if(!enable) hr=setup.root->DeleteTask(setup.name.p,0);
    else if(!active) hr=task->put_Enabled(VARIANT_TRUE);
    if(FAILED(hr)) return hr;
    detail::Com<IRegisteredTask> check;
    hr=setup.inspect(check,active);
    if(FAILED(hr)) return hr;
    if(enable ? (!active || hr!=S_OK) : (hr!=S_FALSE)) return E_FAIL;
    return S_OK;
}
} // namespace PortableStartup
