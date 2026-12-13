#pragma once
#include <windows.h>
#include <winsqlite/winsqlite3.h>
#include <filesystem>
#include <string>
#include <cwchar>
#pragma comment(lib,"winsqlite3.lib")
// Read only the latest local profile's Gridshot rows on an explicit F6 request.
inline std::wstring localResults(){
    namespace fs=std::filesystem;
    try{
        wchar_t home[32768]{};
        DWORD n=GetEnvironmentVariableW(L"USERPROFILE",home,32768);
        if(!n||n>=32768)return L"无法读取本地用户路径。";
        fs::path base=fs::path(home)/L"AppData/LocalLow/Statespace/aimlab_tb/Users",file;
        for(auto& entry:fs::directory_iterator(base)){
            if(!entry.is_directory())continue;
            auto path=entry.path()/L"LocalDB/Klutch.bytes";
            if(fs::is_regular_file(path)&&(file.empty()||fs::last_write_time(path)>fs::last_write_time(file)))file=path;
        }
        if(file.empty())return L"找不到本机训练记录。";
        sqlite3* db=nullptr;
        if(sqlite3_open_v2(file.u8string().c_str(),&db,SQLITE_OPEN_READONLY,nullptr)!=SQLITE_OK){
            if(db)sqlite3_close(db);
            return L"无法只读打开本地成绩，请稍后重试。";
        }
        sqlite3_busy_timeout(db,80);
        const char* sql="SELECT coalesce(datetime(createDate,'+8 hours'),createDate),score,"
            "json_extract(performance,'$.killTotal'),json_extract(performance,'$.accTotal'),"
            "json_extract(performance,'$.killsPerSec'),hasReplay FROM TaskData "
            "WHERE taskName='gridshot' COLLATE NOCASE ORDER BY rowid DESC LIMIT 5";
        sqlite3_stmt* q=nullptr;std::wstring result;
        if(sqlite3_prepare_v2(db,sql,-1,&q,nullptr)==SQLITE_OK){
            while(sqlite3_step(q)==SQLITE_ROW){
                wchar_t line[256]{};
                const auto date=static_cast<const wchar_t*>(sqlite3_column_text16(q,0));
                swprintf_s(line,L"%s      %d 分      %s\n命中 %d 次   ·   准确率 %.2f%%   ·   每秒 %.3f 次\n\n",
                    date?date:L"时间未知",sqlite3_column_int(q,1),sqlite3_column_int(q,5)?L"有回放标记":L"无回放标记",
                    sqlite3_column_int(q,2),sqlite3_column_double(q,3),sqlite3_column_double(q,4));
                result+=line;
            }
        }
        if(q)sqlite3_finalize(q);
        sqlite3_close(db);
        if(result.empty())return L"未读取到 Gridshot 成绩。请等游戏结算后重试。";
        return result+L"时间按东八区显示。来自最近更新的本机档案，无法据此确认服务器收录情况。";
    }catch(...){return L"本地成绩暂不可用。";}
}
