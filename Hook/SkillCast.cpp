#include "pch.h"
#include "SkillCast.h"
#include "Resources/ClientVersion.h"
#include "ResMan.h"

#include <unordered_map>

namespace {
	// CUserLocal::DoActiveSkill decides by the id of the skill what it does, and does nothing for an unknown one.
	// These are the places in it where the known skills go. On TMS121 they are the push sequences before the
	// DoActiveSkill_* helper calls; the buff and party buff go through the same StatChange call there.
	struct FailedJump {
		DWORD dwAddress;
		size_t nOpcode;
		BYTE opcode[2];
	};
	struct SkillCastAddresses {
		DWORD dwMeleeAttack;
		DWORD dwShootAttack;
		DWORD dwMagicAttack;
		DWORD dwBuff;
		DWORD dwPartyBuff;
		DWORD dwDebuff;
		DWORD dwSummon;
		DWORD dwResult;
		BYTE resultCode[10];
		DWORD dwUsed;
		DWORD dwNotUsed;
		BYTE notUsedCode[6];
		DWORD dwNotUsedNext;
		const FailedJump* failedJumps;
		size_t nFailedJumps;
	};
	// The result of a known skill: cmp dword ptr [ebp+8], 0; jne kUsed. Then follows the end for a skill that wasn't used.
	// The end reloads esi and ecx from the frame. An unknown skill jumps here.
	// These failed jumps go to the end because a known skill can't be used now, so they must not look like an unknown one.
	const FailedJump kFailedJumps113[] = {
		{ 0x00987A4E, 2, { 0x0F, 0x84 } },
		{ 0x00987F75, 2, { 0x0F, 0x8F } },
		{ 0x0098829D, 2, { 0x0F, 0x8F } },
		{ 0x00988319, 1, { 0xE9 } },
	};
	// The short jg at 0x00ADB82F also goes to the end, but its rel8 cannot reach the trampoline; a known skill
	// that fails there lands in Unknown_Hook and is dispatched again after the check, which is harmless.
	const FailedJump kFailedJumps121[] = {
		{ 0x00ADBC30, 1, { 0xE9 } },
		{ 0x00ADBD98, 1, { 0xE9 } },
		{ 0x00ADC0AA, 2, { 0x0F, 0x84 } },
		{ 0x00ADC0D2, 2, { 0x0F, 0x8F } },
	};
	const SkillCastAddresses kSkillCast113 = {
		0x00988388, 0x009883E0, 0x0098802C, 0x009883B6, 0x009883CA, 0x00987E6A, 0x00987EAC,
		0x00987059, { 0x83, 0x7D, 0x08, 0x00, 0x0F, 0x85, 0xC3, 0x13, 0x00, 0x00 }, 0x00988426,
		0x00987063, { 0x8B, 0x75, 0xE4, 0x8B, 0x4D, 0xC4 }, 0x00987069,
		kFailedJumps113, _countof(kFailedJumps113),
	};
	const SkillCastAddresses kSkillCast121 = {
		0x00ADBDFE, 0x00ADBEE2, 0x00ADBE11, 0x00ADB831, 0x00ADB831, 0x00ADB42D, 0x00ADC04A,
		0x00ADB844, { 0x83, 0x7D, 0x08, 0x00, 0x0F, 0x85, 0x04, 0x09, 0x00, 0x00 }, 0x00ADC152,
		0x00ADB84E, { 0x8B, 0x75, 0xE4, 0x8B, 0x4D, 0xB8 }, 0x00ADB854,
		kFailedJumps121, _countof(kFailedJumps121),
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const SkillCastAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kSkillCast121 : kSkillCast113;
	}

	// info/type of the newer clients. The names come from what the client does with the skills that both have
	enum SkillType {
		kTypeAreaAttack = 1,
		kTypeAttack = 2,
		kTypeBuff = 10,
		kTypeBuffWithCondition = 11,
		kTypeHide = 14,
		kTypeAura = 16,
		kTypeDebuff = 32,
		kTypeSummon = 33,
		kTypeCancelBuff = 34,
	};

	enum class Kind {
		Attack,
		MagicAttack,
		Buff,
		PartyBuff,
		Debuff,
		Summon,
	};

	static std::unordered_map<int, Kind> skills;

	// The property can have it as a number or as text
	int GetInt(IWzProperty* pParent, const wchar_t* sName) {
		_variant_t value;
		if (FAILED(pParent->get_item(_bstr_t(sName), &value)) || value.vt == VT_EMPTY || value.vt == VT_UNKNOWN || value.vt == VT_DISPATCH ||
			FAILED(VariantChangeType(&value, &value, 0, VT_I4))) {
			return 0;
		}
		return value.lVal;
	}

	bool IsRangedWeapon(int nWeaponType) {
		return nWeaponType == 45 || nWeaponType == 46 || nWeaponType == 47 || nWeaponType == 49; // Bow, crossbow, claw and gun
	}

	// 0 for a skill that can't be used, such as a passive one
	DWORD __cdecl FindTarget(int nSkillID, int nWeaponType) {
		const auto it = skills.find(nSkillID);
		if (it == skills.end()) {
			return 0;
		}
		switch (it->second) {
		case Kind::Attack:
			return IsRangedWeapon(nWeaponType) ? Addresses().dwShootAttack : Addresses().dwMeleeAttack;
		case Kind::MagicAttack:
			return Addresses().dwMagicAttack;
		case Kind::Buff:
			return Addresses().dwBuff;
		case Kind::PartyBuff:
			return Addresses().dwPartyBuff;
		case Kind::Debuff:
			return Addresses().dwDebuff;
		case Kind::Summon:
			return Addresses().dwSummon;
		}
		return 0;
	}

	const DWORD kUsedAsm113 = 0x00988426;
	const DWORD kUsedAsm121 = 0x00ADC152;
	const DWORD kNotUsedNextAsm113 = 0x00987069;
	const DWORD kNotUsedNextAsm121 = 0x00ADB854;

	__declspec(naked) void NotUsed() {
		__asm {
			mov esi, [ebp - 0x1C]
			mov ecx, [ebp - 0x3C]
			jmp kNotUsedNextAsm113
		}
	}

	__declspec(naked) void NotUsed121() {
		__asm {
			mov esi, [ebp - 0x1C]
			mov ecx, [ebp - 0x48]
			jmp kNotUsedNextAsm121
		}
	}

	void* NotUsedTarget() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? (void*)NotUsed121 : (void*)NotUsed;
	}

	__declspec(naked) void Result_Hook() {
		__asm {
			cmp dword ptr [ebp + 8], 0
			je notUsed
			jmp kUsedAsm113
		notUsed:
			jmp NotUsed
		}
	}

	__declspec(naked) void Result_Hook121() {
		__asm {
			cmp dword ptr [ebp + 8], 0
			je notUsed121
			jmp kUsedAsm121
		notUsed121:
			jmp NotUsed121
		}
	}

	// esi is the id of the skill, ebx the CUserLocal and [ebp-18h] the type of the weapon
	__declspec(naked) void Unknown_Hook() {
		__asm {
			push dword ptr [ebp - 0x18]
			push esi
			call FindTarget
			add esp, 8
			test eax, eax
			je notUsed
			jmp eax
		notUsed:
			jmp NotUsed
		}
	}

	__declspec(naked) void Unknown_Hook121() {
		__asm {
			push dword ptr [ebp - 0x18]
			push esi
			call FindTarget
			add esp, 8
			test eax, eax
			je notUsed121
			jmp eax
		notUsed121:
			jmp NotUsed121
		}
	}

	bool Write(DWORD dwAddress, const void* pCode, size_t nSize) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, nSize, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memcpy((void*)dwAddress, pCode, nSize);
		VirtualProtect((void*)dwAddress, nSize, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, nSize);
		return true;
	}

	bool WriteJump(DWORD dwAddress, void* pTarget, size_t nSize) {
		std::vector<BYTE> code(nSize, 0x90);
		code[0] = 0xE9;
		*reinterpret_cast<DWORD*>(&code[1]) = (DWORD)pTarget - (dwAddress + 5);
		return Write(dwAddress, code.data(), code.size());
	}

	// Nothing is changed unless everything is where it should be
	bool CheckClient() {
		const SkillCastAddresses& a = Addresses();
		struct TargetCheck {
			DWORD dwAddress;
			BYTE code[6];
		};
		const TargetCheck targets113[] = {
			{ a.dwMeleeAttack, { 0xFF, 0x75, 0xEC, 0x8B, 0xCB, 0xFF } }, // push [ebp-14h]; mov ecx, ebx; push [ebp-10h]
			{ a.dwShootAttack, { 0xFF, 0x75, 0xEC, 0x8B, 0xCB, 0xFF } },
			{ a.dwMagicAttack, { 0xFF, 0x75, 0xEC, 0x8B, 0xCB, 0xFF } },
			{ a.dwSummon, { 0xFF, 0x75, 0xEC, 0x8B, 0xCB, 0xFF } },
			{ a.dwBuff, { 0xFF, 0x75, 0xE8, 0x8B, 0x4D, 0xF0 } }, // push [ebp-18h]; mov ecx, [ebp-10h]
			{ a.dwPartyBuff, { 0xFF, 0x75, 0xE8, 0x8B, 0x4D, 0xF0 } },
			{ a.dwDebuff, { 0x6A, 0x04, 0xE9, 0xD8, 0xF1, 0xFF } }, // push 4
		};
		const TargetCheck targets121[] = {
			{ a.dwMeleeAttack, { 0xFF, 0x75, 0xE8, 0x8B, 0x4D, 0xF0 } }, // push [ebp-18h]; mov ecx, [ebp-10h]
			{ a.dwShootAttack, { 0xFF, 0x75, 0xE8, 0x8B, 0x4D, 0xF0 } },
			{ a.dwMagicAttack, { 0xFF, 0x75, 0xE8, 0x8B, 0x4D, 0xF0 } },
			{ a.dwSummon, { 0xFF, 0x75, 0xE8, 0x8B, 0x4D, 0xF0 } },
			{ a.dwBuff, { 0x6A, 0x01, 0xFF, 0x75, 0xE8, 0x8B } }, // push 1; push [ebp-18h]; mov ecx, ...
			{ a.dwPartyBuff, { 0x6A, 0x01, 0xFF, 0x75, 0xE8, 0x8B } },
			{ a.dwDebuff, { 0x6A, 0x04, 0xE9, 0xFF, 0x03, 0x00 } }, // push 4; jmp StatChange
		};
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		const TargetCheck* targets = bIs121 ? targets121 : targets113;
		const size_t nTargets = bIs121 ? _countof(targets121) : _countof(targets113);
		for (size_t i = 0; i < nTargets; i++) {
			if (memcmp((const void*)targets[i].dwAddress, targets[i].code, sizeof(targets[i].code)) != 0) {
				return false;
			}
		}
		for (size_t i = 0; i < a.nFailedJumps; i++) {
			const FailedJump& jump = a.failedJumps[i];
			const DWORD dwOffset = jump.dwAddress + jump.nOpcode;
			if (memcmp((const void*)jump.dwAddress, jump.opcode, jump.nOpcode) != 0 || *(const DWORD*)dwOffset != a.dwNotUsed - (dwOffset + 4)) {
				return false;
			}
		}
		return memcmp((const void*)a.dwResult, a.resultCode, sizeof(a.resultCode)) == 0 &&
			memcmp((const void*)a.dwNotUsed, a.notUsedCode, sizeof(a.notUsedCode)) == 0;
	}
}

namespace SkillCast {
	bool Hook() {
		if (!CheckClient()) {
			DEBUG(L"Unable to match the use of skills");
			return false;
		}
		const SkillCastAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		// The unknown skills last: the others must not go there by then
		bool ok = WriteJump(a.dwResult, bIs121 ? (void*)Result_Hook121 : (void*)Result_Hook, sizeof(a.resultCode));
		for (size_t i = 0; i < a.nFailedJumps; i++) {
			const FailedJump& jump = a.failedJumps[i];
			const DWORD dwOffset = jump.dwAddress + jump.nOpcode;
			const DWORD dwDistance = (DWORD)NotUsedTarget() - (dwOffset + 4);
			ok = ok && Write(dwOffset, &dwDistance, sizeof(dwDistance));
		}
		return ok && WriteJump(a.dwNotUsed, bIs121 ? (void*)Unknown_Hook121 : (void*)Unknown_Hook, sizeof(a.notUsedCode));
	}

	void Add(int nSkillID, IWzProperty* pSkill) {
		const IWzPropertyPtr pInfo = ResMan::GetProperty(pSkill, L"info");
		if (pInfo == nullptr) {
			return;
		}
		// A few passive skills have the type of a buff
		if (GetInt(pSkill, L"psd") != 0 && ResMan::GetProperty(pSkill, L"action") == nullptr) {
			return;
		}
		switch (GetInt(pInfo, L"type")) {
		case kTypeAreaAttack:
		case kTypeAttack:
			skills[nSkillID] = GetInt(pInfo, L"magicDamage") != 0 ? Kind::MagicAttack : Kind::Attack;
			break;
		case kTypeBuff:
		case kTypeBuffWithCondition:
		case kTypeHide:
		case kTypeAura:
			skills[nSkillID] = GetInt(pInfo, L"massSpell") != 0 ? Kind::PartyBuff : Kind::Buff;
			break;
		case kTypeDebuff:
		case kTypeCancelBuff:
			skills[nSkillID] = Kind::Debuff;
			break;
		case kTypeSummon:
			skills[nSkillID] = Kind::Summon;
			break;
		}
	}
}
