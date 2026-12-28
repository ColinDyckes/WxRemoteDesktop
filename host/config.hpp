#pragma once
#include <string>
#include <map>
#include <sstream>
#include <iomanip>
#include <fstream>
#include <filesystem>
#include <stdexcept>
#include <cwctype>
// Deliberately flat JSON schema: string and integer values only; reject malformed input.
namespace config {
using Values=std::map<std::wstring,std::wstring>;
inline std::wstring quote(const std::wstring& s){
    std::wstring r=L"\""; for(auto c:s){if(c==L'\\'||c==L'"')r+=L'\\'; if(c<32)throw std::runtime_error("Invalid control character");r+=c;}return r+L"\"";
}
inline Values parse(const std::wstring& s){
    size_t i=0;auto ws=[&]{while(i<s.size()&&iswspace(s[i]))++i;};
    auto take=[&](wchar_t c){ws();if(i==s.size()||s[i++]!=c)throw std::runtime_error("Invalid JSON");};
    auto str=[&](){take(L'"');std::wstring r;while(i<s.size()){auto c=s[i++];if(c==L'"')return r;
        if(c==L'\\'){if(i==s.size())break;c=s[i++];if(c!=L'\\'&&c!=L'"'&&c!=L'/')throw std::runtime_error("Unsupported JSON escape");}
        if(c<32){throw std::runtime_error("Invalid JSON string");}r+=c;}throw std::runtime_error("Unterminated JSON");};
    Values v;take(L'{');ws();if(i<s.size()&&s[i]==L'}'){++i;ws();if(i!=s.size())throw std::runtime_error("Trailing JSON");return v;}
    for(;;){auto key=str();take(L':');ws();std::wstring value;
        if(i<s.size()&&s[i]==L'"')value=str();else {while(i<s.size()&&s[i]>=L'0'&&s[i]<=L'9')value+=s[i++];if(value.empty())throw std::runtime_error("Invalid number");}
        if(!v.emplace(key,value).second)throw std::runtime_error("Duplicate JSON field");
        ws();if(i<s.size()&&s[i]==L'}'){++i;break;}take(L',');}
    ws();if(i!=s.size())throw std::runtime_error("Trailing JSON");return v;
}
inline int integer(const Values& v,const std::wstring& k,int lo,int hi){
    auto s=v.at(k);size_t end=0;int n=std::stoi(s,&end);if(end!=s.size()||n<lo||n>hi)throw std::runtime_error("Config numeric range");return n;
}
inline std::wstring serialize(const Values& v){
    std::wstring r=L"{\n";bool first=true;
    for(const auto& kv:v){if(!first)r+=L",\n";first=false;r+=L"  "+quote(kv.first)+L": ";
        r+=(kv.first==L"port"||(kv.first==L"fps"&&kv.second!=L"auto")||kv.first==L"bitrateMbps")?kv.second:quote(kv.second);}
    return r+L"\n}\n";
}
}
