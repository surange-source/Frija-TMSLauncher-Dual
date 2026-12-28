#include "pch.h"
#include "Anticheat.h"

#include "Resources/ClientVersion.h"

namespace {
	struct AntiCheatAddresses {
		DWORD dwBig5Cmp; // cmp eax, 3B6h in WinMain, the locale check
		DWORD dwHSKeySite; // call StopKeyCrypt / jmp +5 / call StartKeyCrypt
		DWORD dwIsInstJe; // je in CWvsApp::SetUp, skipping the SecurityClient calls when it is not instantiated
		BYTE isInstCode[8];
		DWORD dwClearModule; // CSecurityClient::ClearModule entry
		BYTE clearModuleCode[8];
		DWORD dwRenderFrame; // IWzGr2D::RenderFrame entry
		DWORD dwRenderFrameJmp; // In CWvsApp::Run, where the VM-protected callers rejoin RenderFrame
		BYTE renderFrameJmpCode[15];
	};
	const AntiCheatAddresses kAntiCheat113 = {
		0x00A0DD86, 0x00A1AD26, 0x00A11996, { 0x74, 0x21, 0x8B, 0x0D, 0x38, 0x1C, 0xBF, 0x00 },
		0x00A6D746, { 0xB8, 0xF0, 0x3B, 0xB1, 0x00, 0xE8, 0xCC, 0xD0 },
		0x0077CE68, 0x00A12745, { 0x6A, 0x01, 0xFF, 0x15, 0xFC, 0x54, 0xBF, 0x00, 0x8B, 0x45, 0x08, 0x83, 0x38, 0x00, 0x75 },
	};
	const AntiCheatAddresses kAntiCheat121 = {
		0x00B7FF8E, 0x00B8FE3B, 0x00B84FF6, { 0x74, 0x21, 0x8B, 0x0D, 0xD0, 0x45, 0xDA, 0x00 },
		0x00BEDE7F, { 0xB8, 0x88, 0x8B, 0xCA, 0x00, 0xE8, 0x73, 0xEF },
		0x00844D68, 0x00B86310, { 0x6A, 0x01, 0xFF, 0x15, 0x44, 0x93, 0xDA, 0x00, 0x8B, 0x45, 0x08, 0x83, 0x38, 0x00, 0x75 },
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const AntiCheatAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kAntiCheat121 : kAntiCheat113;
	}
	const BYTE kRenderFrameCode[] = { 0x56, 0x8B, 0xF1, 0x8B, 0x06, 0x57, 0x56, 0xFF };
	const BYTE kBig5CmpCode[] = { 0x3D, 0xB6, 0x03, 0x00, 0x00 };
	const BYTE kRetCode[] = { 0x31, 0xC0, 0xC3 }; // xor eax, eax / ret

	bool WriteBytesAt(DWORD dwAddress, const BYTE* pCode, size_t nSize) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, nSize, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memcpy((void*)dwAddress, pCode, nSize);
		VirtualProtect((void*)dwAddress, nSize, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, nSize);
		return true;
	}

	bool WriteByteAt(DWORD dwAddress, BYTE value) {
		return WriteBytesAt(dwAddress, &value, sizeof(value));
	}

	// CRC
	ULONG_PTR uRenderFrameAddress = 0;
	ULONG_PTR uRenderFrameJmpVMAddress = 0;
	// TMS113 int __thiscall IWzGr2D::RenderFrame(void *this)
	int(__thiscall* _IWzGr2D__RenderFrame)(void* ecx);
	int __fastcall IWzGr2D__RenderFrame_Hook(void* ecx, void* edx) {
		// IWzGr2D::RenderFrame ret has multiple callers and set it to jump maybe unstable
		// So there set some conditions to avoid client crash
		auto bRetAddr = (BYTE*)_ReturnAddress();
		if (bRetAddr[-0x05] == 0xE8) {
			ULONG_PTR Call = (ULONG_PTR)&bRetAddr[-0x05] + *(ULONG_PTR*)&bRetAddr[-0x04] + 0x05;

			if (Call == uRenderFrameAddress) {
				// Prevent the client from getting stuck when selecting character
				return _IWzGr2D__RenderFrame(ecx);
			}
			// MSEA v102 jmp vmed, vmed: jmp RenderFrame
			// 00B975B5 - call 004172E2 // RenderFrame
			// 004172E2 - jmp 0083C5F0 // wtf
			auto bCall = (BYTE*)Call;
			if (bCall[0x00] == 0xE9) {
				Call = Call + *(ULONG_PTR*)&bCall[0x01] + 0x05;
				if (Call == uRenderFrameAddress) {
					// Prevent the client crash when entering field
					return _IWzGr2D__RenderFrame(ecx);
				}
			}
		}
		if (bRetAddr[0x00] == 0x68 && bRetAddr[0x05] == 0xE9 && bRetAddr[0x0A] == 0x68) { // 68 ?? ?? ?? ?? E9 ?? ?? ?? ?? 68
			// TMS113 IWzGr2D::RenderFrame ret(0x0077CE88)->VM Protect(0x00D7276E)
			*(ULONG_PTR*)_AddressOfReturnAddress() = uRenderFrameJmpVMAddress;
		}
		else if (bRetAddr[0x00] == 0xE8 && bRetAddr[0x05] == 0xE9) { // E8 ?? ?? ?? ?? E9
			// TMS152 IWzGr2D::RenderFrame ret(0x00733DF8)->VM Protect(0x0120E68A)
			*(ULONG_PTR*)_AddressOfReturnAddress() = uRenderFrameJmpVMAddress;
		}
		else if (bRetAddr[0x00] == 0x50 && bRetAddr[0x01] == 0x9C) { // 50 9C
			// TMS159 IWzGr2D::RenderFrame ret(0x007A3E01)->VM Protect(0x0121FF3D)
			*(ULONG_PTR*)_AddressOfReturnAddress() = uRenderFrameJmpVMAddress;
		}
		else if (bRetAddr[0x00] == 0xE8 && bRetAddr[0x05] == 0x81) { // E8 ?? ?? ?? ?? 81
			// TMS160 IWzGr2D::RenderFrame ret(0x007D046A)->VM Protect(0x01754E16)
			*(ULONG_PTR*)_AddressOfReturnAddress() = uRenderFrameJmpVMAddress;
		}
		else if (bRetAddr[0x00] == 0xE8 && bRetAddr[0x05] == 0xC0) { // E8 ?? ?? ?? ?? C0
			// TMS170 IWzGr2D::RenderFrame ret(0x008EB1A2)->VM Protect(0x017CED4C)
			*(ULONG_PTR*)_AddressOfReturnAddress() = uRenderFrameJmpVMAddress;
		}
		else if (bRetAddr[0x00] == 0x60 && bRetAddr[0x01] == 0xE9) { // 60 E9
			// TMS175 IWzGr2D::RenderFrame ret(0x00976BBF)->VM Protect(0x00FD1D4B)
			*(ULONG_PTR*)_AddressOfReturnAddress() = uRenderFrameJmpVMAddress;
		}
		else if (bRetAddr[0x00] == 0x60 && bRetAddr[0x01] == 0xC7) { // 60 C7
			// TMS177 IWzGr2D::RenderFrame ret(0x009D47A1)->VM Protect(0x01998D10)
			*(ULONG_PTR*)_AddressOfReturnAddress() = uRenderFrameJmpVMAddress;
		}
		else if (bRetAddr[0x00] == 0xE9 && bRetAddr[0x05] == 0x34) { // E9 ?? ?? ?? ?? 34
			// TMS182 IWzGr2D::RenderFrame ret(0x00A56AD7)->VM Protect(0x01DF5EDF)
			*(ULONG_PTR*)_AddressOfReturnAddress() = uRenderFrameJmpVMAddress;
		}

		return _IWzGr2D__RenderFrame(ecx);
	}

	bool RemoveHSKey() {
		const AntiCheatAddresses& a = Addresses();
		const DWORD dwSite = a.dwHSKeySite;
		if (*(const BYTE*)(dwSite + 5) != 0xEB || *(const BYTE*)(dwSite + 6) != 0x05 ||
			*(const BYTE*)(dwSite + 0x0C) != 0x66) {
			DEBUG(L"Unable find HS Key");
			return false;
		}
		const DWORD dwStartKeyCrypt = dwSite + 5 + *(const LONG*)(dwSite + 1);
		const DWORD dwStopKeyCrypt = dwSite + 0x0C + *(const LONG*)(dwSite + 8);
		return WriteBytesAt(dwStartKeyCrypt, kRetCode, sizeof(kRetCode)) &&
			WriteBytesAt(dwStopKeyCrypt, kRetCode, sizeof(kRetCode));
	}
}

namespace AntiCheat {

	bool RemoveLocaleCheck() {
		const AntiCheatAddresses& a = Addresses();
		if (memcmp((const void*)a.dwBig5Cmp, kBig5CmpCode, sizeof(kBig5CmpCode)) != 0) {
			DEBUG(L"Unable find WinMain Big5");
			return false;
		}
		const DWORD dwCheckAddress = a.dwBig5Cmp + 5;
		auto bCheck = (BYTE*)(dwCheckAddress);
		if (bCheck[0] == 0x74) {
			// short jump 0x74
			return WriteByteAt(dwCheckAddress, 0xEB);
		}
		else if (bCheck[0] == 0x0F) {
			// near jump 0x0F 0x84
			return WriteByteAt(dwCheckAddress, 0x90) && WriteByteAt(dwCheckAddress + 1, 0xE9);
		}
		else {
			DEBUG(L"Unknown jmp");
			return false;
		}
	}

	bool RemoveSecurityClient() {
		const AntiCheatAddresses& a = Addresses();
		if (memcmp((const void*)a.dwIsInstJe, a.isInstCode, sizeof(a.isInstCode)) != 0) {
			DEBUG(L"Unable find CSecurityClient::IsInstantiated");
			return false;
		}
		if (!RemoveHSKey()) {
			return false;
		}
		// TMS113-TMS121 easy HS: turn the je over the SecurityClient calls in
		// CWvsApp::SetUp into an unconditional jump, so those calls are
		// always skipped, whether the instance exists or not
		return WriteByteAt(a.dwIsInstJe, 0xEB);
	}

	bool RemoveTerminationError()
	{
		const AntiCheatAddresses& a = Addresses();
		if (memcmp((const void*)a.dwClearModule, a.clearModuleCode, sizeof(a.clearModuleCode)) != 0) {
			DEBUG(L"Unable find CSecurityClient::ClearModule");
			return false;
		}
		return WriteBytesAt(a.dwClearModule, kRetCode, sizeof(kRetCode));
	}

	bool RemoveRenderFrameCheck() {
		const AntiCheatAddresses& a = Addresses();
		if (memcmp((const void*)a.dwRenderFrame, kRenderFrameCode, sizeof(kRenderFrameCode)) != 0 ||
			memcmp((const void*)a.dwRenderFrameJmp, a.renderFrameJmpCode, sizeof(a.renderFrameJmpCode)) != 0) {
			return false;
		}
		uRenderFrameAddress = a.dwRenderFrame;
		uRenderFrameJmpVMAddress = a.dwRenderFrameJmp;
		SADDR(&_IWzGr2D__RenderFrame, uRenderFrameAddress);
		return SHOOK(true, &_IWzGr2D__RenderFrame, IWzGr2D__RenderFrame_Hook);
	}
}
