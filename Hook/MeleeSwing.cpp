#include "pch.h"
#include "MeleeSwing.h"
#include "Resources/ClientVersion.h"

namespace {
	// A shot is first tried as a swing: TryDoingMeleeAttack returns 0 if no monster is in reach, and then the client shoots.
	// pnShootRange0 is only given for a shot. It receives the distance where the shot starts, which is the reach of the swing

	// The client addresses differ per version; the code below is shared except for the
	// 13-argument TryDoingMeleeAttack of TMS121 and its frame layout in the swing block
	struct MeleeAddresses {
		DWORD dwTryMelee; // CUserLocal::TryDoingMeleeAttack
		DWORD dwTryShoot; // CUserLocal::TryDoingShootAttack
		DWORD dwSkillCalls[3]; // The calls for a skill. The one for the attack key stays as it is
		DWORD dwGetMortalBlow;
		DWORD dwMortalCall;
		DWORD dwFindHitMob; // CMobPool::FindHitMobInTrapezoid
		DWORD dwFindHitMobCalls[2];
		size_t nFindHitMobCalls;
		DWORD dwEncode1; // COutPacket::Encode1
		DWORD dwEncodeRangeCall;
		DWORD dwSwing; // In TryDoingMeleeAttack: monsters are in reach and mortal blow didn't shoot
		DWORD dwNoMonster; // Cleans up and returns 0
		DWORD dwMonstersArray; // lea eax, [ebp + x]: the monsters in reach
	};
	const MeleeAddresses kMelee113 = {
		0x00969EE5,
		0x0096EDF1,
		{ 0x0096581A, 0x0097A735, 0x00988A4B },
		0x0076F29F,
		0x0096B94D,
		0x006AA010,
		{ 0x0096FCDE, 0 },
		1,
		0x0040661F,
		0x00971DCD,
		0x0096BA1D,
		0x0096B8EC,
		0x0096B8BA,
	};
	const MeleeAddresses kMelee121 = {
		0x00AB39F0,
		0x00ABB70B,
		{ 0x00AACE86, 0x00ACA4D6, 0x00ADC804 },
		0x0082D75A,
		0x00AB5C97,
		0x00739A37,
		{ 0x00ABC9B6, 0x00ABC9F2 },
		2,
		0x00406CBA,
		0x00ABF8A9,
		0x00AB5D67,
		0x00AB5AD4,
		0x00AB5AA2,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const MeleeAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kMelee121 : kMelee113;
	}

	// int __thiscall CUserLocal::TryDoingMeleeAttack(CUserLocal *this, SKILLENTRY *pSkill, int nSLV, int *pnShootRange0, ...), set in Remove()
	static int(__thiscall* CUserLocal__TryDoingMeleeAttack)(void* ecx, void* pSkill, int nSLV, int* pnShootRange0, int a4, int a5, int a6, int a7) = nullptr;
	// The 13 parameters of the TMS121 function are this plus 12 stack values. There are only 12
	// pushes at each of the three skill call sites; an extra parameter in the hook made __fastcall
	// clean 4 bytes too many after the call, so DoActiveSkill_ShootAttack returned into the stack.
	static int(__thiscall* CUserLocal__TryDoingMeleeAttack121)(void* ecx, void* pSkill, int nSLV, int* pnShootRange0, int a4, int a5, int a6, int a7, void* pGrenade, int a9, int a10, int nTimeBombX, int nTimeBombY) = nullptr;

	// int __cdecl get_mortal_blow_prob(CharacterData *pCharacter, SKILLENTRY **ppSkill, int *pnSLV), set in Remove()
	static int(__cdecl* GetMortalBlow)(void* pCharacter, void** ppSkill, int* pnSLV) = nullptr;

	// CMob *__thiscall CMobPool::FindHitMobInTrapezoid(CMobPool *this, int x0, int x1, int x2, int y, int r, int bGuidedMob, int nSkillID), set in Remove()
	static void*(__thiscall* CMobPool__FindHitMobInTrapezoid)(void* ecx, int x0, int x1, int x2, int y, int r, int bGuidedMob, int nSkillID) = nullptr;

	// void __thiscall COutPacket::Encode1(COutPacket *this, unsigned char n), set in Remove()
	static void(__thiscall* COutPacket__Encode1)(void* ecx, int n) = nullptr;

	// The jump targets of the swing block, per version (see Swing_Hook121)
	const DWORD kNoMonster113 = 0x0096B8EC;
	const DWORD kSwingNext113 = 0x0096BA24;
	const DWORD kNoMonster121 = 0x00AB5AD4;
	const DWORD kSwingNext121 = 0x00AB5D6E;

	static bool bSkill = false;
	// The shot that replaces a swing. Only valid until TryDoingShootAttack returns
	static void* pCloseMob = nullptr;
	static int nCloseRange = 0;

	int __fastcall SkillMelee_Hook(void* ecx, void* edx, void* pSkill, int nSLV, int* pnShootRange0, int a4, int a5, int a6, int a7) {
		bSkill = true;
		const int nResult = CUserLocal__TryDoingMeleeAttack(ecx, pSkill, nSLV, pnShootRange0, a4, a5, a6, a7);
		bSkill = false;
		return nResult;
	}

	// The same hook for the 13-parameter TryDoingMeleeAttack of TMS121 (this + 12 stack values)
	int __fastcall SkillMelee_Hook121(void* ecx, void* edx, void* pSkill, int nSLV, int* pnShootRange0, int a4, int a5, int a6, int a7, void* pGrenade, int a9, int a10, int nTimeBombX, int nTimeBombY) {
		bSkill = true;
		const int nResult = CUserLocal__TryDoingMeleeAttack121(ecx, pSkill, nSLV, pnShootRange0, a4, a5, a6, a7, pGrenade, a9, a10, nTimeBombX, nTimeBombY);
		bSkill = false;
		return nResult;
	}

	// Mortal blow shoots an arrow of its own, which would replace the skill
	int __cdecl GetMortalBlow_Hook(void* pCharacter, void** ppSkill, int* pnSLV) {
		return bSkill ? 0 : GetMortalBlow(pCharacter, ppSkill, pnSLV);
	}

	__declspec(naked) void Swing_Hook() {
		__asm {
			cmp dword ptr [ebp + 0x10], 0 // pnShootRange0
			je swing
			cmp dword ptr [ebp - 0xA18], 0 // Number of monsters in reach
			je swing
			mov eax, dword ptr [ebp - 0x968] // The first one
			mov pCloseMob, eax
			mov ecx, dword ptr [ebp + 0x10]
			mov eax, dword ptr [ecx]
			mov nCloseRange, eax
			mov dword ptr [ecx], 0 // Shoot from the player, otherwise the arrow starts behind the monster
			jmp kNoMonster113
		swing:
			cmp dword ptr [ebp - 0xA18], 0
			jmp kSwingNext113
		}
	}

	// The same hook for TMS121, whose frame lays the count and the array deeper
	__declspec(naked) void Swing_Hook121() {
		__asm {
			cmp dword ptr [ebp + 0x10], 0 // pnShootRange0
			je swing
			cmp dword ptr [ebp - 0xA44], 0 // Number of monsters in reach
			je swing
			mov eax, dword ptr [ebp - 0x984] // The first one
			mov pCloseMob, eax
			mov ecx, dword ptr [ebp + 0x10]
			mov eax, dword ptr [ecx]
			mov nCloseRange, eax
			mov dword ptr [ecx], 0 // Shoot from the player, otherwise the arrow starts behind the monster
			jmp kNoMonster121
		swing:
			cmp dword ptr [ebp - 0xA44], 0
			jmp kSwingNext121
		}
	}

	// The area of a shot has no height at the player and widens with the distance, so it can miss a small monster
	// or one on a slope that the swing would have hit
	void* __fastcall FindHitMob_Hook(void* ecx, void* edx, int x0, int x1, int x2, int y, int r, int bGuidedMob, int nSkillID) {
		void* pMob = CMobPool__FindHitMobInTrapezoid(ecx, x0, x1, x2, y, r, bGuidedMob, nSkillID);
		return pMob == nullptr ? pCloseMob : pMob;
	}

	// The server takes no arrow or star and ignores its attack if the distance is 0
	void __fastcall EncodeRange_Hook(void* ecx, void* edx, int nRange) {
		COutPacket__Encode1(ecx, pCloseMob == nullptr ? nRange : nCloseRange);
	}

	// TMS113 int __thiscall CUserLocal::TryDoingShootAttack(CUserLocal *this, SKILLENTRY *pSkill, int nSLV, int nShootRange0, int bMortalBlow, int tKeyDown, unsigned int nRand)
	static int(__thiscall* _CUserLocal__TryDoingShootAttack)(void* ecx, void* pSkill, int nSLV, int nShootRange0, int bMortalBlow, int tKeyDown, unsigned int nRand) = nullptr;
	int __fastcall CUserLocal__TryDoingShootAttack_Hook(void* ecx, void* edx, void* pSkill, int nSLV, int nShootRange0, int bMortalBlow, int tKeyDown, unsigned int nRand) {
		const int nResult = _CUserLocal__TryDoingShootAttack(ecx, pSkill, nSLV, nShootRange0, bMortalBlow, tKeyDown, nRand);
		pCloseMob = nullptr;
		return nResult;
	}

	bool IsCallTo(DWORD dwCall, DWORD dwTarget) {
		return *(const BYTE*)dwCall == 0xE8 && dwCall + 5 + *(const DWORD*)(dwCall + 1) == dwTarget;
	}

	// Also used for a jump
	bool WriteBranch(DWORD dwAddress, BYTE opcode, void* pTarget) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, 5, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(BYTE*)dwAddress = opcode;
		*(DWORD*)(dwAddress + 1) = (DWORD)pTarget - (dwAddress + 5);
		VirtualProtect((void*)dwAddress, 5, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, 5);
		return true;
	}

	// Nothing is changed unless every function is where it should be
	bool CheckClient() {
		const MeleeAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		struct CodeCheck {
			DWORD dwAddress;
			BYTE code[7];
		};
		const CodeCheck codes113[] = {
			{ a.dwTryMelee, { 0xB8, 0x8D, 0x35, 0xB0, 0x00, 0xE8, 0x2D } },
			{ a.dwTryShoot, { 0xB8, 0x8D, 0x36, 0xB0, 0x00, 0xE8, 0x21 } },
			{ a.dwSwing, { 0x83, 0xBD, 0xE8, 0xF5, 0xFF, 0xFF, 0x00 } },
			{ a.dwNoMonster, { 0x83, 0xA5, 0xD0, 0xF2, 0xFF, 0xFF, 0x00 } },
			{ a.dwMonstersArray, { 0x8D, 0x85, 0x98, 0xF6, 0xFF, 0xFF, 0x50 } }, // The monsters in reach
		};
		const CodeCheck codes121[] = {
			{ a.dwTryMelee, { 0xB8, 0x45, 0x60, 0xC9, 0x00, 0xE8, 0x02 } },
			{ a.dwTryShoot, { 0xB8, 0x81, 0x61, 0xC9, 0x00, 0xE8, 0xE7 } },
			{ a.dwSwing, { 0x83, 0xBD, 0xBC, 0xF5, 0xFF, 0xFF, 0x00 } },
			{ a.dwNoMonster, { 0x83, 0xA5, 0x2C, 0xF1, 0xFF, 0xFF, 0x00 } },
			{ a.dwMonstersArray, { 0x8D, 0x85, 0x7C, 0xF6, 0xFF, 0xFF, 0x50 } }, // The monsters in reach
		};
		const CodeCheck* codes = bIs121 ? codes121 : codes113;
		const size_t nCodes = bIs121 ? _countof(codes121) : _countof(codes113);
		for (size_t i = 0; i < nCodes; i++) {
			if (memcmp((const void*)codes[i].dwAddress, codes[i].code, sizeof(codes[i].code)) != 0) {
				return false;
			}
		}
		for (DWORD dwCall : a.dwSkillCalls) {
			if (!IsCallTo(dwCall, a.dwTryMelee)) {
				return false;
			}
		}
		if (!IsCallTo(a.dwMortalCall, a.dwGetMortalBlow) || !IsCallTo(a.dwEncodeRangeCall, a.dwEncode1)) {
			return false;
		}
		for (size_t i = 0; i < a.nFindHitMobCalls; i++) {
			if (!IsCallTo(a.dwFindHitMobCalls[i], a.dwFindHitMob)) {
				return false;
			}
		}
		return true;
	}
}

namespace MeleeSwing {
	bool Remove() {
		if (!CheckClient()) {
			DEBUG(L"Unable to match the attack functions of the client");
			return false;
		}
		const MeleeAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		CUserLocal__TryDoingMeleeAttack = reinterpret_cast<int(__thiscall*)(void* ecx, void* pSkill, int nSLV, int* pnShootRange0, int a4, int a5, int a6, int a7)>(a.dwTryMelee);
		CUserLocal__TryDoingMeleeAttack121 = reinterpret_cast<int(__thiscall*)(void* ecx, void* pSkill, int nSLV, int* pnShootRange0, int a4, int a5, int a6, int a7, void* pGrenade, int a9, int a10, int nTimeBombX, int nTimeBombY)>(a.dwTryMelee);
		GetMortalBlow = reinterpret_cast<int(__cdecl*)(void* pCharacter, void** ppSkill, int* pnSLV)>(a.dwGetMortalBlow);
		CMobPool__FindHitMobInTrapezoid = reinterpret_cast<void*(__thiscall*)(void* ecx, int x0, int x1, int x2, int y, int r, int bGuidedMob, int nSkillID)>(a.dwFindHitMob);
		COutPacket__Encode1 = reinterpret_cast<void(__thiscall*)(void* ecx, int n)>(a.dwEncode1);
		SADDR(&_CUserLocal__TryDoingShootAttack, a.dwTryShoot);
		bool ok = SHOOK(true, &_CUserLocal__TryDoingShootAttack, CUserLocal__TryDoingShootAttack_Hook) &&
			WriteBranch(a.dwMortalCall, 0xE8, GetMortalBlow_Hook) &&
			WriteBranch(a.dwEncodeRangeCall, 0xE8, EncodeRange_Hook);
		for (size_t i = 0; i < a.nFindHitMobCalls; i++) {
			ok = ok && WriteBranch(a.dwFindHitMobCalls[i], 0xE8, FindHitMob_Hook);
		}
		void* pSkillHook = bIs121 ? (void*)SkillMelee_Hook121 : (void*)SkillMelee_Hook;
		for (DWORD dwCall : a.dwSkillCalls) {
			ok = ok && WriteBranch(dwCall, 0xE8, pSkillHook);
		}
		// Last, because it needs all the others
		return ok && WriteBranch(a.dwSwing, 0xE9, bIs121 ? (void*)Swing_Hook121 : (void*)Swing_Hook);
	}
}
