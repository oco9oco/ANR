#pragma once
// Shared by both Win32 launchers. The caller supplies its directory, title and layer identifiers.
struct Target { fs::path exe;std::wstring tail; };
bool allowed(const fs::path& path){
    auto n=path.filename().wstring();
    return !_wcsicmp(n.c_str(),L"DOOMTheDarkAges.exe")||!_wcsicmp(n.c_str(),L"ScopeProbe.exe");
}
bool fileExists(const fs::path& p){
    std::error_code ec;
    return fs::is_regular_file(p,ec);
}
std::wstring trim(std::wstring s){
    auto a=s.find_first_not_of(L" \t\r\n");
    if(a==std::wstring::npos)return {};
    return s.substr(a,s.find_last_not_of(L" \t\r\n")-a+1);
}
Target parseTarget(std::wstring s){
    s=trim(s);
    if(s.empty())return {};
    // Steam may supply a quoted path, redundant outer quotes, or an
    // unquoted absolute path with spaces. Never search PATH or run a shell.
    auto first=s.find_first_not_of(L'"');
    if(first==std::wstring::npos)return {};
    auto end=first?s.find(L'"',first):std::wstring::npos;
    if(end==std::wstring::npos){
        for(size_t i=first;i+4<=s.size();i++){
            if(_wcsnicmp(s.c_str()+i,L".exe",4))continue;
            size_t next=i+4;
            if(next==s.size()||s[next]==L'"'||s[next]==L' '||s[next]==L'\t'){
                end=next;break;
            }
        }
    }
    if(end==std::wstring::npos)return {};
    fs::path p=trim(s.substr(first,end-first));
    if(!allowed(p))return {};
    while(end<s.size()&&s[end]==L'"')end++;
    if(end<s.size()&&s[end]!=L' '&&s[end]!=L'\t')return {};
    std::wstring tail=trim(s.substr(end));
    if(first>=2&&!tail.empty()&&tail.back()==L'"'&&std::count(tail.begin(),tail.end(),L'"')%2)
        tail.pop_back();
    if(!p.is_absolute()){
        if(p.has_root_name()||p.has_root_directory())return {};
        if(!_wcsicmp(p.filename().c_str(),L"ScopeProbe.exe"))p=dir/p.filename();
        else {
            std::error_code ec;auto full=fs::absolute(p,ec);
            if(ec)return {};
            p=full;
        }
    }
    return {p.lexically_normal(),tail};
}
std::wstring command(const Target& t){
    std::wstring c=L"\""+t.exe.wstring()+L"\"";
    if(!t.tail.empty())c+=L" "+t.tail;
    return c;
}
void failure(HWND w,const std::wstring& stage,DWORD code,const fs::path& p={}){
    wchar_t msg[1024]{};
    if(code)FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
                           nullptr,code,0,msg,1024,nullptr);
    auto text=stage+L"\n"+p.wstring()+L"\nWin32 "+std::to_wstring(code)+L"  "+msg;
    if(code==ERROR_ELEVATION_REQUIRED)text+=L"\nCheck compatibility settings. Run the game and Steam at normal privilege.";
    if(code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND)text+=L"\nExtract the entire ZIP to the same folder.";
    MessageBoxW(w,text.c_str(),launchTitle,MB_ICONERROR);
}
bool selectGame(HWND w,Target& target){
    wchar_t file[32768]{};
    OPENFILENAMEW f{};f.lStructSize=sizeof(f);f.hwndOwner=w;
    f.lpstrTitle=L"Scope - Select DOOMTheDarkAges.exe in your Steam game folder";
    f.lpstrFilter=L"DOOM The Dark Ages\0DOOMTheDarkAges.exe\0Executables\0*.exe\0\0";
    f.lpstrFile=file;f.nMaxFile=32768;
    f.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;
    if(!GetOpenFileNameW(&f)){
        auto code=CommDlgExtendedError();
        if(code)failure(w,L"File dialog failed",code);
        return false;
    }
    fs::path p(file);
    if(!p.is_absolute()||_wcsicmp(p.filename().c_str(),L"DOOMTheDarkAges.exe")){
        MessageBoxW(w,L"Only DOOMTheDarkAges.exe can be selected.",launchTitle,MB_ICONWARNING);
        return false;
    }
    target.exe=p;
    return true;
}
bool spawn(HWND w,const Target& target,bool check=false){
    if(!target.exe.is_absolute()||!allowed(target.exe))return false;
    std::wstring c=command(target);
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    auto parent=target.exe.parent_path();
    if(!CreateProcessW(target.exe.c_str(),c.data(),nullptr,nullptr,FALSE,0,nullptr,parent.c_str(),&si,&pi)){
        auto code=GetLastError();
        if(!check)failure(w,L"CreateProcessW failed",code,target.exe);
        return false;
    }
    CloseHandle(pi.hThread);
    DWORD rc=0;
    if(check&&(WaitForSingleObject(pi.hProcess,10000)!=WAIT_OBJECT_0||!GetExitCodeProcess(pi.hProcess,&rc)))rc=1;
    CloseHandle(pi.hProcess);
    return rc==0;
}
bool launch(HWND w,PWSTR raw,void (*beforeLaunch)(const fs::path&)=nullptr){
    for(auto n:{layerDll,layerManifest}){
        if(!fileExists(dir/n)){failure(w,L"Missing layer file",ERROR_FILE_NOT_FOUND,dir/n);return false;}
    }
    auto arg=trim(raw);auto target=parseTarget(arg);
    if(arg==L"--demo")target={dir/L"ScopeProbe.exe",L""};
    if(arg==L"--pick")target={};
    if(!fileExists(target.exe)){
        if(!_wcsicmp(target.exe.filename().c_str(),L"ScopeProbe.exe")){
            if(fileExists(dir/L"ScopeProbe.exe"))target.exe=dir/L"ScopeProbe.exe";
            else {failure(w,L"Missing test app",ERROR_FILE_NOT_FOUND,dir/L"ScopeProbe.exe");return false;}
        }else{
            if(arg!=L"--pick"){
                auto msg=target.exe.empty()?std::wstring(L"Could not parse the Steam executable path."):
                    L"File not found:\n"+target.exe.wstring();
                msg+=L"\nSelect DOOMTheDarkAges.exe manually? Unrecognized launcher arguments will not be passed.";
                if(MessageBoxW(w,msg.c_str(),launchTitle,MB_OKCANCEL|MB_ICONINFORMATION)!=IDOK)return false;
            }
            if(!selectGame(w,target))return false;
        }
    }
    for(auto key:{L"VK_ADD_LAYER_PATH",L"VK_INSTANCE_LAYERS"}){
        wchar_t old[32768]{};
        DWORD n=GetEnvironmentVariableW(key,old,32768);
        if(n>=32768){failure(w,key,ERROR_BUFFER_OVERFLOW);return false;}
        auto val=!wcscmp(key,L"VK_ADD_LAYER_PATH")?dir.wstring():std::wstring(layerName);
        if(n)val+=std::wstring(L";")+old;
        if(!SetEnvironmentVariableW(key,val.c_str())){failure(w,key,GetLastError());return false;}
    }
    if(beforeLaunch)beforeLaunch(target.exe);
    return spawn(w,target);
}
