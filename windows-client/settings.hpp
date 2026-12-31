#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <map>
#include <iterator>
#include "../host/config.hpp"
namespace wxrd::client {
struct Settings {std::wstring ip,port=L"48990",token;};
inline constexpr wchar_t settingsKey[]=L"Software\\WxRemoteDesktop\\WindowsClient";
inline std::wstring readString(HKEY key,const wchar_t* name){
    wchar_t value[256]{};DWORD size=sizeof(value);
    if(RegGetValueW(key,nullptr,name,RRF_RT_REG_SZ,nullptr,value,&size)!=ERROR_SUCCESS)return {};
    return value;
}
inline Settings loadSettings(const wchar_t* path=settingsKey){
    Settings result;HKEY key=nullptr;
    if(RegOpenKeyExW(HKEY_CURRENT_USER,path,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS)return result;
    result.ip=readString(key,L"Host");auto p=readString(key,L"Port");if(!p.empty())result.port=p;
    DWORD size=0;
    if(RegGetValueW(key,nullptr,L"Token",RRF_RT_REG_BINARY,nullptr,nullptr,&size)==ERROR_SUCCESS&&size>0&&size<8192){
        std::vector<BYTE> encrypted(size);
        if(RegGetValueW(key,nullptr,L"Token",RRF_RT_REG_BINARY,nullptr,encrypted.data(),&size)==ERROR_SUCCESS){
            DATA_BLOB in{size,encrypted.data()},out{};
            if(CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)){
                if(out.cbData==64*sizeof(wchar_t))
                    result.token.assign(reinterpret_cast<wchar_t*>(out.pbData),64);
                SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
            }
        }
    }
    RegCloseKey(key);return result;
}
inline bool saveSettings(const Settings& value,const wchar_t* path=settingsKey){
    HKEY key=nullptr;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,path,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)!=ERROR_SUCCESS)return false;
    auto put=[&](const wchar_t* name,const std::wstring& s){return RegSetValueExW(key,name,0,REG_SZ,reinterpret_cast<const BYTE*>(s.c_str()),DWORD((s.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;};
    bool ok=put(L"Host",value.ip)&&put(L"Port",value.port);
    if(value.token.empty()){auto r=RegDeleteValueW(key,L"Token");ok=ok&&(r==ERROR_SUCCESS||r==ERROR_FILE_NOT_FOUND);}
    else{
        DATA_BLOB in{DWORD(value.token.size()*sizeof(wchar_t)),reinterpret_cast<BYTE*>(const_cast<wchar_t*>(value.token.data()))},out{};
        if(CryptProtectData(&in,L"Wx Remote Desktop pairing token",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)){
            ok=(RegSetValueExW(key,L"Token",0,REG_BINARY,out.pbData,out.cbData)==ERROR_SUCCESS)&&ok;
            LocalFree(out.pbData);
        }else ok=false;
    }
    RegCloseKey(key);return ok;
}

// Local, user-scoped profile file; old registry values are only a migration source.
struct Profiles {
    std::wstring lastTarget;
    std::map<std::wstring,Settings> targets;
};
inline std::filesystem::path profilePath(){
    wchar_t path[32768]{};
    auto n=GetEnvironmentVariableW(L"LOCALAPPDATA",path,DWORD(std::size(path)));
    if(!n||n>=std::size(path))throw std::runtime_error("Local application data unavailable");
    return std::filesystem::path(path)/L"WxRemoteDesktop"/L"WxRemoteDesktopTargets.json";
}
inline std::string utf8(const std::wstring& s){
    if(s.empty())return {};
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    if(!n)throw std::runtime_error("Invalid profile text");
    std::string out(n,'\0');WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);return out;
}
inline std::wstring wide(const std::string& s){
    if(s.empty())return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);
    if(!n)throw std::runtime_error("Invalid profile UTF-8");
    std::wstring out(n,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n);return out;
}
inline std::wstring protect(const std::wstring& token){
    if(token.empty())return {};
    DATA_BLOB in{DWORD(token.size()*sizeof(wchar_t)),reinterpret_cast<BYTE*>(const_cast<wchar_t*>(token.data()))},out{};
    if(!CryptProtectData(&in,L"Wx Remote Desktop pairing token",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))throw std::runtime_error("DPAPI protect failed");
    std::wstring hex;const wchar_t* digits=L"0123456789abcdef";
    for(DWORD i=0;i<out.cbData;++i){hex+=digits[out.pbData[i]>>4];hex+=digits[out.pbData[i]&15];}
    LocalFree(out.pbData);return hex;
}
inline std::wstring unprotect(const std::wstring& hex){
    if(hex.empty())return {};
    if(hex.size()%2||hex.size()>16384)return {};
    std::vector<BYTE> b;auto digit=[](wchar_t c){return c>=L'0'&&c<=L'9'?int(c-L'0'):c>=L'a'&&c<=L'f'?int(c-L'a'+10):-1;};
    for(size_t i=0;i<hex.size();i+=2){int hi=digit(hex[i]),lo=digit(hex[i+1]);if(hi<0||lo<0)return {};b.push_back(BYTE(hi*16+lo));}
    DATA_BLOB in{DWORD(b.size()),b.data()},out{};std::wstring token;
    if(CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)){
        if(out.cbData==64*sizeof(wchar_t))token.assign(reinterpret_cast<wchar_t*>(out.pbData),64);
        SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
    }return token;
}
inline Profiles loadProfiles(const std::filesystem::path& path){
    Profiles result;
    if(!std::filesystem::exists(path)){auto legacy=loadSettings();if(!legacy.ip.empty()){result.lastTarget=legacy.ip;result.targets.emplace(legacy.ip,std::move(legacy));}return result;}
    if(std::filesystem::file_size(path)>1024*1024)throw std::runtime_error("Profile file too large");
    std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Cannot read profiles");
    std::string bytes((std::istreambuf_iterator<char>(f)),{});
    auto v=config::parse(wide(bytes));result.lastTarget=v.at(L"lastTarget");
    auto count=config::integer(v,L"profileCount",0,256);
    for(int i=0;i<count;++i){auto k=L"profile."+std::to_wstring(i)+L".";
        auto name=v.at(k+L"name");if(name.empty()||name.size()>128||!result.targets.emplace(name,Settings{v.at(k+L"hostAddress"),v.at(k+L"port"),unprotect(v.at(k+L"protectedToken"))}).second)throw std::runtime_error("Invalid target profile");
    }
    return result;
}
inline bool saveProfiles(const Profiles& profiles,const std::filesystem::path& path){
    try{
        if(profiles.targets.size()>256)return false;
        config::Values values{{L"lastTarget",profiles.lastTarget},{L"profileCount",std::to_wstring(profiles.targets.size())}};
        size_t i=0;for(auto& entry:profiles.targets){auto k=L"profile."+std::to_wstring(i++)+L".";
            values[k+L"name"]=entry.first;values[k+L"hostAddress"]=entry.second.ip;values[k+L"port"]=entry.second.port;values[k+L"protectedToken"]=protect(entry.second.token);}
        auto bytes=utf8(config::serialize(values));std::filesystem::create_directories(path.parent_path());
        auto tmp=path;tmp+=L".tmp."+std::to_wstring(GetCurrentProcessId());
        {std::ofstream f(tmp,std::ios::binary|std::ios::trunc);f.write(bytes.data(),std::streamsize(bytes.size()));f.close();if(!f){std::filesystem::remove(tmp);return false;}}
        if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){std::filesystem::remove(tmp);return false;}
        return true;
    }catch(...){return false;}
}
}
