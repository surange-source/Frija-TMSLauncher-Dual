#include "pch.h"
#include "Diag.h"

#if IS_DEBUG_MODE
void DiagLogW(const wchar_t* message) {
	wchar_t path[MAX_PATH] = {};
	HMODULE hModule = nullptr;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		(LPCWSTR)&DiagLogW, &hModule)) {
		return;
	}
	const DWORD length = GetModuleFileNameW(hModule, path, MAX_PATH);
	if (length == 0 || length >= MAX_PATH) {
		return;
	}
	wchar_t* pSlash = wcsrchr(path, L'\\');
	if (pSlash == nullptr) {
		return;
	}
	wcscpy_s(pSlash + 1, MAX_PATH - (pSlash + 1 - path), L"hook_diag.log");

	const int bytes = WideCharToMultiByte(CP_UTF8, 0, message, -1, nullptr, 0, nullptr, nullptr);
	if (bytes <= 1) {
		return;
	}
	char* pBuffer = (char*)_alloca(bytes);
	WideCharToMultiByte(CP_UTF8, 0, message, -1, pBuffer, bytes, nullptr, nullptr);

	HANDLE hFile = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hFile == INVALID_HANDLE_VALUE) {
		return;
	}
	SetFilePointer(hFile, 0, nullptr, FILE_END);
	DWORD written = 0;
	WriteFile(hFile, pBuffer, bytes - 1, &written, nullptr);
	WriteFile(hFile, "\r\n", 2, &written, nullptr);
	CloseHandle(hFile);
}
#endif
