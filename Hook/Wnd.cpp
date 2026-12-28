#include "pch.h"
#include "Wnd.h"
#include "resource.h"

#include "Resources/ClientVersion.h"

namespace {
	// mov [ebp+...], 10h / push 3: the window style immediate the client starts with
	const DWORD kWindowMode113 = 0x00A13F19;
	const DWORD kWindowMode121 = 0x00B87C30;
	const BYTE kWindowModeCode[] = { 0xC7, 0x45, 0xDC, 0x10, 0x00, 0x00, 0x00, 0x6A };

	bool WriteByteAt(DWORD dwAddress, BYTE value) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, 1, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(BYTE*)dwAddress = value;
		VirtualProtect((void*)dwAddress, 1, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, 1);
		return true;
	}
}

namespace Wnd {

	bool FixWindowMode() {
		// Window mode is needed to run old client with recent displays
		// or change display settings 59.9 fps to 60.1 fps, 60.1 fps may allow to use full screen mode
		const DWORD dwAddress = ClientVersion::Get() == ClientVersion::Id::V121 ? kWindowMode121 : kWindowMode113;
		if (memcmp((const void*)dwAddress, kWindowModeCode, sizeof(kWindowModeCode)) != 0) {
			return false;
		}
		return WriteByteAt(dwAddress + 0x03, 0x00);
	}

	void FixMinimizeButton(DWORD& dwStyle) {
		// TMS113-TMS118 don't show the minimize button when using window mode
		dwStyle |= WS_MINIMIZEBOX;
	}

	HICON GetIcon(bool isSmall) {
		HMODULE hModule = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCWSTR>(&GetIcon), &hModule)) {
			return NULL;
		}
		int cx = GetSystemMetrics(isSmall ? SM_CXSMICON : SM_CXICON);
		int cy = GetSystemMetrics(isSmall ? SM_CYSMICON : SM_CYICON);
		return static_cast<HICON>(LoadImageW(hModule, MAKEINTRESOURCEW(IDI_GAME_ICON), IMAGE_ICON, cx, cy, LR_SHARED));
	}

	void SetIcon(HWND hWnd) {
		for (bool isSmall : { false, true }) {
			HICON hIcon = GetIcon(isSmall);
			if (hIcon == NULL) {
				DEBUG(L"Unable to load the window icon");
				continue;
			}
			// Not SendMessage: the client's window procedure doesn't need to see this message
			DefWindowProcA(hWnd, WM_SETICON, isSmall ? ICON_SMALL : ICON_BIG, reinterpret_cast<LPARAM>(hIcon));
		}
	}
}