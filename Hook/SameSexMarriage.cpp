#include "pch.h"
#include "SameSexMarriage.h"
#include "Resources/ClientVersion.h"

namespace {
	// CWvsContext::SendEngagementRequest, used by an engagement ring box.
	// It does nothing at all unless the player is a man: cmp [ebx+disp], esi (m_nGender) and jne to the end.
	// The gender of the other character isn't checked by the client, the server answers that one
	struct MarriageAddresses {
		DWORD dwGenderCheck;
		BYTE compareGender[6];
	};
	const MarriageAddresses kMarriage113 = { 0x00A2AE9E, { 0x39, 0xB3, 0x24, 0x20, 0x00, 0x00 } };
	const MarriageAddresses kMarriage121 = { 0x00BA1F81, { 0x39, 0xB3, 0x28, 0x20, 0x00, 0x00 } };
	// An unknown version uses the TMS113 addresses and fails every check below
	const MarriageAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kMarriage121 : kMarriage113;
	}
	const BYTE kJne[] = { 0x0F, 0x85, 0xAF, 0x01, 0x00, 0x00 };
	const BYTE kNop[] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
	static_assert(sizeof(kJne) == sizeof(kNop), "The jump is replaced in place");

	// The place matches the client, so it can be switched
	static bool bMatched = false;

	bool Write(DWORD dwAddress, const BYTE* pBytes, size_t size) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, size, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memcpy((void*)dwAddress, pBytes, size);
		VirtualProtect((void*)dwAddress, size, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, size);
		return true;
	}
}

namespace SameSexMarriage {
	bool Hook() {
		const MarriageAddresses& a = Addresses();
		const DWORD kJump = a.dwGenderCheck + sizeof(a.compareGender);
		if (memcmp((const void*)a.dwGenderCheck, a.compareGender, sizeof(a.compareGender)) != 0 ||
			memcmp((const void*)kJump, kJne, sizeof(kJne)) != 0) {
			DEBUG(L"Unable to match the gender check of the engagement");
			return false;
		}
		bMatched = true;
		return true;
	}

	// The same thread that runs the code, called once at startup from Hook.ini
	bool Enable(bool bEnable) {
		if (!bMatched) {
			return !bEnable;
		}
		const DWORD kJump = Addresses().dwGenderCheck + sizeof(Addresses().compareGender);
		return bEnable ? Write(kJump, kNop, sizeof(kNop)) : Write(kJump, kJne, sizeof(kJne));
	}
}
