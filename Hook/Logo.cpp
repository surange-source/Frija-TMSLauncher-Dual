#include "pch.h"
#include "Logo.h"

#include "Resources/ClientVersion.h"

namespace {
	// CLogo::Update+0x2E: call CLogo::LogoEnd
	struct LogoAddresses {
		DWORD dwUpdate;
		DWORD dwLogoEnd;
		BYTE code[8];
	};
	const LogoAddresses kLogo113 = { 0x00662261, 0x00661E59, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x30, 0x00, 0x57 } };
	const LogoAddresses kLogo121 = { 0x006E867C, 0x006E8354, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x34, 0x00, 0x57 } };
	const LogoAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kLogo121 : kLogo113;
	}

	bool WriteJump(DWORD dwAddress, DWORD dwTarget) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, 5, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(BYTE*)dwAddress = 0xE9;
		*(DWORD*)(dwAddress + 1) = dwTarget - (dwAddress + 5);
		VirtualProtect((void*)dwAddress, 5, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, 5);
		return true;
	}
}

namespace Logo {
	bool Skip() {
		const LogoAddresses& a = Addresses();
		if (memcmp((const void*)a.dwUpdate, a.code, sizeof(a.code)) != 0) {
			DEBUG(L"Unable find CLogo::Update");
			return false;
		}
		const DWORD dwCall = a.dwUpdate + 0x2E;
		if (*(const BYTE*)dwCall != 0xE8 || dwCall + 5 + *(const LONG*)(dwCall + 1) != a.dwLogoEnd) {
			DEBUG(L"Unable find CLogo::LogoEnd");
			return false;
		}
		// CLogo::LogoEnd creates the login stage. Both functions are __thiscall without arguments,
		// so the first update can jump to it and the client ends the logo by itself
		return WriteJump(a.dwUpdate, a.dwLogoEnd);
	}
}
