#include "pch.h"
#include "LoginUI.h"

#include "Resources/ClientVersion.h"

namespace {
	// One CreateCtrl call per button to remove, checked by the 9 bytes ending
	// with the call itself (push id / push esi / call [eax+20h|24h])
	struct Button {
		DWORD dwCall;
		BYTE code[9];
	};
	// TMS113: find account, find password, soft keyboard, join, official website
	const Button kButtons113[] = {
		{ 0x006545E5, { 0x68, 0xEA, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x20 } },
		{ 0x0065465F, { 0x68, 0xEB, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x20 } },
		{ 0x006546D9, { 0x68, 0xEF, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x20 } },
		{ 0x00654750, { 0x68, 0xEC, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x20 } },
		{ 0x006547C7, { 0x68, 0xED, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x20 } },
	};
	// TMS121: the soft keyboard button (1007) no longer exists
	const Button kButtons121[] = {
		{ 0x006D999E, { 0x68, 0xEA, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x24 } },
		{ 0x006D9A18, { 0x68, 0xEB, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x24 } },
		{ 0x006D9A8F, { 0x68, 0xEC, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x24 } },
		{ 0x006D9B06, { 0x68, 0xED, 0x03, 0x00, 0x00, 0x56, 0xFF, 0x50, 0x24 } },
	};
	const BYTE kPopCreateCtrlArgs[] = { 0x83, 0xC4, 0x18 }; // add esp, 18 (6 arguments)

	bool WriteBytes(DWORD dwAddress, const BYTE* pCode, size_t nSize) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, nSize, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memcpy((void*)dwAddress, pCode, nSize);
		VirtualProtect((void*)dwAddress, nSize, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, nSize);
		return true;
	}
}

namespace LoginUI {
	bool RemoveButtons() {
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		const Button* pButtons = bIs121 ? kButtons121 : kButtons113;
		const size_t nButtons = bIs121 ? _countof(kButtons121) : _countof(kButtons113);
		bool ok = true;
		for (size_t i = 0; i < nButtons; i++) {
			const Button& button = pButtons[i];
			if (memcmp((const void*)(button.dwCall - 6), button.code, sizeof(button.code)) != 0) {
				DEBUG(L"Unable find login button " + std::to_wstring(button.dwCall));
				ok = false;
				continue;
			}
			// Only CCtrlButton::CreateCtrl is skipped, so the button is never added to the window.
			// The object itself must still exist, because CUITitle keeps and releases it
			ok = WriteBytes(button.dwCall, kPopCreateCtrlArgs, sizeof(kPopCreateCtrlArgs)) && ok;
		}
		return ok;
	}
}
