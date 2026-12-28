#include "pch.h"
#include "EquipSkill.h"
#include "Resources/ClientVersion.h"
#include <algorithm>
#include <vector>

namespace {
	// The client addresses and CUISkill offsets differ per version; the code below is shared
	struct EquipAddresses {
		DWORD dwSkillInfo; // TSingleton<CSkillInfo>::ms_pInstance
		size_t nTabRootsOffset; // CUISkill: ZArray<long>, the skill root of every tab
		size_t nTabOffset; // The CCtrlTab
		DWORD dwGetSkill;
		DWORD dwInsertSkill;
		DWORD dwAssignSkill;
		DWORD dwGetSkillRootVisible; // CUISkill::GetSkillRootVisible
		DWORD dwGetSkillLevelUpState; // CWvsContext::GetSkillLevelUpState
	};
	const EquipAddresses kEquip113 = {
		0x00BED244, 0x3E0, 0x3E8, 0x00766C34, 0x00770B0F, 0x00770619, 0x008C4CD5, 0x00A25127,
	};
	const EquipAddresses kEquip121 = {
		0x00D9FB58, 0x9B4, 0x9BC, 0x008230E3, 0x00830493, 0x0082FF0D, 0x009E8CFA, 0x00B9B764,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const EquipAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kEquip121 : kEquip113;
	}
	const size_t kCurrentTabOffset = 0x3C; // CCtrlTab, in both versions
	const size_t kSkillsOffset = 0x8; // SKILLROOT: ZArray<ZRef<SKILLENTRY>>, in both versions

	// Set in Hook()
	static void** gSkillInfo = nullptr;

	struct SKILLREF {
		DWORD dwUnused;
		DWORD* pEntry; // SKILLENTRY, starts with the id of the skill
	};

	// SKILLENTRY *__thiscall CSkillInfo::GetSkill(CSkillInfo *this, int nSkillID), set in Hook()
	static DWORD* (__thiscall* CSkillInfo__GetSkill)(void* ecx, DWORD dwSkillId) = nullptr;
	// ZRef<SKILLENTRY> *__thiscall ZArray<ZRef<SKILLENTRY>>::InsertBefore(ZArray<ZRef<SKILLENTRY>> *this, int nIndex), -1 is the end, set in Hook()
	static SKILLREF* (__thiscall* InsertSkill)(void* ecx, int nIndex) = nullptr;
	// ZRef<SKILLENTRY> *__thiscall ZRef<SKILLENTRY>::operator=(ZRef<SKILLENTRY> *this, const ZRef<SKILLENTRY> *r), adds a reference, set in Hook()
	static SKILLREF* (__thiscall* AssignSkill)(void* ecx, const SKILLREF* r) = nullptr;

	static std::vector<DWORD> skills;

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	// The number of elements is in front of the first one
	DWORD GetCount(const void* pArray) {
		return pArray == nullptr ? 0 : ((const DWORD*)pArray)[-1];
	}

	bool IsListed(const SKILLREF* pSkills, const DWORD* pEntry) {
		const SKILLREF* pEnd = pSkills + GetCount(pSkills);
		return std::any_of(pSkills, pEnd, [pEntry](const SKILLREF& skill) { return skill.pEntry == pEntry; });
	}

	bool IsBeginner(DWORD dwRoot) {
		return dwRoot % 1000 < 10; // Evan and newer jobs have one of their own, such as 2001
	}

	// TMS113 SKILLROOT *__thiscall CUISkill::GetSkillRootVisible(CUISkill *this, int bReload)
	// Only the skill window uses it. The windows of the SP reset scrolls have their own and must not offer these skills
	static void*(__thiscall* _CUISkill__GetSkillRootVisible)(void* ecx, int bReload) = nullptr;
	void* __fastcall CUISkill__GetSkillRootVisible_Hook(void* ecx, void* edx, int bReload) {
		void* pVisible = _CUISkill__GetSkillRootVisible(ecx, bReload);
		if (!bReload || skills.empty() || gSkillInfo == nullptr) {
			return pVisible;
		}
		const DWORD* pRoots = Field<const DWORD*>(ecx, Addresses().nTabRootsOffset);
		const DWORD dwRoots = GetCount(pRoots);
		const DWORD dwTab = Field<DWORD>(Field<void*>(ecx, Addresses().nTabOffset), kCurrentTabOffset);
		if (dwTab >= dwRoots || !IsBeginner(pRoots[dwTab])) {
			return pVisible;
		}
		for (DWORD dwSkillId : skills) {
			// Also a skill of the own job, which has a place in another tab: the player looks for all of them here.
			// Only the skills of the beginner itself are already in the list
			const SKILLREF skill = { 0, CSkillInfo__GetSkill(*gSkillInfo, dwSkillId) };
			if (skill.pEntry != nullptr && !IsListed(Field<const SKILLREF*>(pVisible, kSkillsOffset), skill.pEntry)) {
				AssignSkill(InsertSkill((BYTE*)pVisible + kSkillsOffset, -1), &skill);
			}
		}
		return pVisible;
	}

	// TMS113 int __thiscall CWvsContext::GetSkillLevelUpState(CWvsContext *this, const SKILLENTRY *pSkill)
	// 1 enables the button for a skill point, -1 is the highest level. The points would go into a level that isn't shown
	static int(__thiscall* _CWvsContext__GetSkillLevelUpState)(void* ecx, const DWORD* pSkill) = nullptr;
	int __fastcall CWvsContext__GetSkillLevelUpState_Hook(void* ecx, void* edx, const DWORD* pSkill) {
		if (std::find(skills.begin(), skills.end(), *pSkill) != skills.end()) {
			return -1;
		}
		return _CWvsContext__GetSkillLevelUpState(ecx, pSkill);
	}

	// Nothing is changed unless every function is where it should be
	bool CheckClient() {
		const EquipAddresses& a = Addresses();
		struct FunctionCheck {
			DWORD dwAddress;
			BYTE code[8];
		};
		const FunctionCheck functions113[] = {
			{ a.dwGetSkill, { 0xB8, 0x54, 0xA9, 0xAD, 0x00, 0xE8, 0xDE, 0x3B } },
			{ a.dwInsertSkill, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x53, 0x56, 0x57 } },
			{ a.dwAssignSkill, { 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C, 0x8B, 0xF1 } },
			{ a.dwGetSkillRootVisible, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x83, 0x7D, 0x08 } },
			{ a.dwGetSkillLevelUpState, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x53, 0x56 } },
		};
		const FunctionCheck functions121[] = {
			{ a.dwGetSkill, { 0xB8, 0x34, 0x6E, 0xC6, 0x00, 0xE8, 0x0F, 0x9D } },
			{ a.dwInsertSkill, { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56, 0x8B, 0xF1 } },
			{ a.dwAssignSkill, { 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C, 0x8B, 0xF1 } },
			{ a.dwGetSkillRootVisible, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x83, 0x7D, 0x08 } },
			{ a.dwGetSkillLevelUpState, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x53, 0x56 } },
		};
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		const FunctionCheck* functions = bIs121 ? functions121 : functions113;
		const size_t nFunctions = bIs121 ? _countof(functions121) : _countof(functions113);
		for (size_t i = 0; i < nFunctions; i++) {
			if (memcmp((const void*)functions[i].dwAddress, functions[i].code, sizeof(functions[i].code)) != 0) {
				return false;
			}
		}
		return true;
	}
}

namespace EquipSkill {
	// The levels follow in an ordinary packet, and the client builds the skill window again for it
	void OnPacket(const BYTE* pData, size_t size) {
		const size_t count = *(const WORD*)pData;
		if (size < kSize + count * sizeof(DWORD)) {
			return;
		}
		const DWORD* pSkills = (const DWORD*)(pData + kSize);
		skills.assign(pSkills, pSkills + count);
	}

	bool Hook() {
		const EquipAddresses& a = Addresses();
		gSkillInfo = reinterpret_cast<void**>(a.dwSkillInfo);
		CSkillInfo__GetSkill = reinterpret_cast<decltype(CSkillInfo__GetSkill)>(a.dwGetSkill);
		InsertSkill = reinterpret_cast<decltype(InsertSkill)>(a.dwInsertSkill);
		AssignSkill = reinterpret_cast<decltype(AssignSkill)>(a.dwAssignSkill);
		if (!CheckClient()) {
			DEBUG(L"Unable to match the skill window of the client");
			return false;
		}
		SADDR(&_CUISkill__GetSkillRootVisible, a.dwGetSkillRootVisible);
		SADDR(&_CWvsContext__GetSkillLevelUpState, a.dwGetSkillLevelUpState);
		return SHOOK(true, &_CUISkill__GetSkillRootVisible, CUISkill__GetSkillRootVisible_Hook) &&
			SHOOK(true, &_CWvsContext__GetSkillLevelUpState, CWvsContext__GetSkillLevelUpState_Hook);
	}
}
