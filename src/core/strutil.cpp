#include "strutil.h"

#include <cstdarg>
#include <cstdio>
#include <cwctype>

std::wstring Format(const wchar_t* fmt, ...)
{
    wchar_t buffer[1024];
    va_list args;
    va_start(args, fmt);
    _vsnwprintf_s(buffer, _countof(buffer), _TRUNCATE, fmt, args);
    va_end(args);
    return buffer;
}

std::wstring ToLower(std::wstring s)
{
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring Trim(const std::wstring& s)
{
    size_t begin = 0;
    size_t end = s.size();
    while (begin < end && (s[begin] == L' ' || s[begin] == L'\t' || s[begin] == L'"')) ++begin;
    while (end > begin && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'"')) --end;
    return s.substr(begin, end - begin);
}

std::wstring ParentDirectory(const std::wstring& path)
{
    const size_t separator = path.find_last_of(L"\\/");
    if (separator == std::wstring::npos) return std::wstring();
    return path.substr(0, separator);
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& leaf)
{
    if (dir.empty()) return leaf;
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + leaf;
    return dir + L"\\" + leaf;
}

std::wstring FileName(const std::wstring& path)
{
    const size_t separator = path.find_last_of(L"\\/");
    return (separator == std::wstring::npos) ? path : path.substr(separator + 1);
}

std::wstring FileStem(const std::wstring& path)
{
    const std::wstring name = FileName(path);
    const size_t dot = name.find_last_of(L'.');
    return (dot == std::wstring::npos) ? name : name.substr(0, dot);
}

std::wstring FileExtension(const std::wstring& path)
{
    const std::wstring name = FileName(path);
    const size_t dot = name.find_last_of(L'.');
    return (dot == std::wstring::npos) ? std::wstring() : ToLower(name.substr(dot));
}
