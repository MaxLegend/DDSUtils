// Small string / path helpers used across both applications.
#pragma once

#include <string>

std::wstring Format(const wchar_t* fmt, ...);
std::wstring ToLower(std::wstring s);
std::wstring Trim(const std::wstring& s);

std::wstring ParentDirectory(const std::wstring& path);
std::wstring JoinPath(const std::wstring& dir, const std::wstring& leaf);
std::wstring FileName(const std::wstring& path);
std::wstring FileStem(const std::wstring& path);
std::wstring FileExtension(const std::wstring& path);  // lowercase, with the dot
