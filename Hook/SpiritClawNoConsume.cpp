#include "pch.h"
#include "SpiritClawNoConsume.h"

#include "Resources/ClientVersion.h"

namespace {
	// TMS121 fixed addresses (the client is loaded at 0x400000). Every site is
	// verified against the original bytes before anything is patched, so a
	// different build changes nothing.
	const DWORD kGetWeaponType = 0x00470897; // get_weapon_type(nItemID), __cdecl
	const BYTE kGetWeaponTypeCode[] = { 0x8B, 0x44, 0x24, 0x04, 0x99 };
	// DoActiveSkill_StatChange, right after the GetSpiritJavelinItemID call:
	// cmp eax, edi / mov [ebp+dwTargetFlag], eax / jnz proceed
	const DWORD kPlayerPatch = 0x00ADD313;
	const BYTE kPlayerCode[] = { 0x3B, 0xC7, 0x89, 0x45, 0x10, 0x75, 0x45 };
	// DoActiveSkill_StatChange_ByPet, right after its GetSpiritJavelinItemID call:
	// test eax, eax / mov [ebp+n], eax / jnz proceed
	const DWORD kPetCheck = 0x00ADDBAB;
	const BYTE kPetCode[] = { 0x85, 0xC0, 0x89, 0x45, 0x94, 0x75, 0x60 };
	const DWORD kPetJnz = kPetCheck + 5;
	// CUserLocal::m_nWeaponItemID in TMS121 (the offset GetSpiritJavelinItemID passes to get_weapon_type)
	const DWORD kWeaponItemIDOffset = 0x3AC;
	const int kThrowingStarWeaponType = 47;

	bool WriteJump(DWORD dwAddress, void* pTarget) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, 5, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(BYTE*)dwAddress = 0xE9;
		*(DWORD*)(dwAddress + 1) = (DWORD)pTarget - (dwAddress + 5);
		VirtualProtect((void*)dwAddress, 5, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, 5);
		return true;
	}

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

	void WriteRel32(BYTE* code, size_t fieldOffset, DWORD target) {
		*(DWORD*)(code + fieldOffset) = target - ((DWORD)code + (DWORD)fieldOffset + 4);
	}

	// Builds the stub the player-path jump lands in. On entry eax holds the
	// GetSpiritJavelinItemID result, ebx is this, esi is pSkill, edi is 0 and
	// [ebp+0x10] is dwTargetFlag (the nSpiritJavelinItemID sent to the server).
	// The stub only clobbers eax/ecx/edx (get_weapon_type may clobber them) and
	// keeps the stack balanced; ebx/esi/edi/ebp survive to both jump targets.
	// It zeroes dwTargetFlag, then either proceeds to send the skill request
	// (weapon is a throwing-star weapon) or falls into the original error
	// block, which shows the not-enough-stars message, as the client does when
	// GetSpiritJavelinItemID returns 0 for a wrong weapon.
	BYTE* BuildStub(DWORD proceed, DWORD error) {
		std::vector<BYTE> code;
		auto Emit = [&code](std::initializer_list<BYTE> bytes) {
			code.insert(code.end(), bytes.begin(), bytes.end());
		};

		Emit({ 0xFF, 0xB3, static_cast<BYTE>(kWeaponItemIDOffset), static_cast<BYTE>(kWeaponItemIDOffset >> 8),
			static_cast<BYTE>(kWeaponItemIDOffset >> 16), static_cast<BYTE>(kWeaponItemIDOffset >> 24) }); // push [ebx+kWeaponItemIDOffset]
		const size_t callField = code.size() + 1;
		Emit({ 0xE8, 0, 0, 0, 0 }); // call get_weapon_type
		Emit({ 0x83, 0xC4, 0x04 }); // add esp, 4
		Emit({ 0x83, 0xF8, static_cast<BYTE>(kThrowingStarWeaponType) }); // cmp eax, kThrowingStarWeaponType
		const size_t jneOffset = code.size();
		Emit({ 0x75, 0 }); // jne wrong weapon (rel8 patched below)
		Emit({ 0xC7, 0x45, 0x10, 0, 0, 0, 0 }); // mov [ebp+dwTargetFlag], 0
		const size_t proceedField = code.size() + 1;
		Emit({ 0xE9, 0, 0, 0, 0 }); // jmp proceed
		code[jneOffset + 1] = static_cast<BYTE>(code.size() - (jneOffset + 2));
		Emit({ 0xC7, 0x45, 0x10, 0, 0, 0, 0 }); // wrong weapon: mov [ebp+dwTargetFlag], 0
		const size_t errorField = code.size() + 1;
		Emit({ 0xE9, 0, 0, 0, 0 }); // jmp error

		BYTE* stub = static_cast<BYTE*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
		if (stub == nullptr) {
			return nullptr;
		}
		memcpy(stub, code.data(), code.size());
		WriteRel32(stub, callField, kGetWeaponType);
		WriteRel32(stub, proceedField, proceed);
		WriteRel32(stub, errorField, error);
		FlushInstructionCache(GetCurrentProcess(), stub, code.size());
		return stub; // Intentionally never freed: the patched jump stays there for the process lifetime
	}
}

namespace SpiritClawNoConsume {
	bool Hook() {
		if (ClientVersion::Get() != ClientVersion::Id::V121) {
			DEBUG(L"Unable to cast Spirit Claw without throwing stars on this client version");
			return false;
		}
		// Nothing is changed unless every site is where it should be
		if (memcmp((const void*)kGetWeaponType, kGetWeaponTypeCode, sizeof(kGetWeaponTypeCode)) != 0) {
			DEBUG(L"Unable to find get_weapon_type for Spirit Claw");
			return false;
		}
		if (memcmp((const void*)kPlayerPatch, kPlayerCode, sizeof(kPlayerCode)) != 0) {
			DEBUG(L"Unable to find the player Spirit Claw cast check");
			return false;
		}
		if (memcmp((const void*)kPetCheck, kPetCode, sizeof(kPetCode)) != 0) {
			DEBUG(L"Unable to find the pet Spirit Claw cast check");
			return false;
		}

		const DWORD dwError = kPlayerPatch + sizeof(kPlayerCode); // lea eax, [ebp+dwTargetFlag]
		const DWORD dwProceed = dwError + *(const BYTE*)(kPlayerPatch + sizeof(kPlayerCode) - 1); // jnz rel8, verified above

		BYTE* stub = BuildStub(dwProceed, dwError);
		if (stub == nullptr) {
			DEBUG(L"Unable to allocate the Spirit Claw stub");
			return false;
		}

		// The pet path already checks the weapon earlier
		// (IsEquippedCorrectWeaponForSkill), so there changing the jump the
		// zero result falls through is enough. It goes first so a failed
		// player patch can roll it back.
		if (!WriteByteAt(kPetJnz, 0xEB)) {
			VirtualFree(stub, 0, MEM_RELEASE);
			return false;
		}
		// Overwrites cmp eax, edi + mov [ebp+dwTargetFlag], eax (5 bytes)
		if (!WriteJump(kPlayerPatch, stub)) {
			WriteByteAt(kPetJnz, 0x75);
			VirtualFree(stub, 0, MEM_RELEASE);
			return false;
		}
		return true;
	}
}
