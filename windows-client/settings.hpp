#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <string>
#include <vector>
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
}
