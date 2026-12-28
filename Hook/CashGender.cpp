#include "pch.h"
#include "CashGender.h"
#include "Resources/ClientVersion.h"

#include <unordered_map>

namespace {
	const int kAnyGender = 2; // 0 is male, 1 is female

	// The client addresses differ per version; the code below is shared.
	// get_gender_from_id only reads the digits of the id: 0104 0 xxx is male, 0104 1 xxx is female.
	// The two callers in the tooltips are left out, they still show the gender of the item.
	// The two callers in ChangePage are left out, they choose the gender icon of the item.
	struct CashAddresses {
		DWORD dwGetGender;
		DWORD dwGetGenderCalls[4];
		DWORD dwGetCommodityGender;
		DWORD dwGetCommodityGenderCalls[2];
		DWORD dwIsCashItem;
		BYTE isCashCode[6];
		DWORD dwIsCashItemName; // push "cash" in the string pool, 0 to skip
		DWORD dwItemInfoInstance; // TSingleton<CItemInfo>::ms_pInstance
	};
	const BYTE kIsCashItemNameCode[] = { 0x68, 0x6E, 0x06, 0x00, 0x00 };
	const CashAddresses kCash113 = {
		0x0046180D,
		{ 0x0046139F, 0x0046156B, 0x004875CE, 0x0050220A }, // is_correct_bodypart, get_bodypart_from_item, PutItem, IsAbleToEquip
		0x004C8203,
		{ 0x004C7456, 0x004C80C6 }, // SetPlateNo, WearCommodity
		0x0060FFFB,
		{ 0xB8, 0x50, 0x06, 0xAC, 0x00, 0xE8 },
		0x00610027,
		0x00BED240,
	};
	const CashAddresses kCash121 = {
		0x004708D3,
		{ 0x0047037A, 0x004705C8, 0x004A00A3, 0x0052CA42 },
		0x004E8905,
		{ 0x004E7A82, 0x004E87C8 },
		0x00685C6D,
		{ 0xB8, 0x94, 0x90, 0xC4, 0x00, 0xE8 },
		0,
		0x00D9FB54,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const CashAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kCash121 : kCash113;
	}

	// Set in Hook()
	static int(__cdecl* get_gender_from_id)(int nItemID) = nullptr;
	static int(__thiscall* GetCommodityGender)(void* ecx, DWORD dwPadding, void* pCommodity) = nullptr;
	static int(__thiscall* IsCashItem)(void* ecx, int nItemID) = nullptr;

	const BYTE kCall = 0xE8;

	// Switched by Hook.ini, see CashGender::Enable
	static bool bAnyGender = false;
	static std::unordered_map<int, bool> cashItems; // Item id -> info/cash, read once

	bool IsCash(int nItemID) {
		auto it = cashItems.find(nItemID);
		if (it == cashItems.end()) {
			void* pItemInfo = *(void**)Addresses().dwItemInfoInstance;
			if (pItemInfo == nullptr) {
				return false;
			}
			it = cashItems.emplace(nItemID, IsCashItem(pItemInfo, nItemID) != 0).first;
		}
		return it->second;
	}

	int __cdecl get_gender_from_id_Hook(int nItemID) {
		const int nGender = get_gender_from_id(nItemID);
		return bAnyGender && nGender != kAnyGender && IsCash(nItemID) ? kAnyGender : nGender;
	}

	// Everything in the cash shop is a cash item. -1 is an item without a gender and stays
	int __fastcall GetCommodityGender_Hook(void* ecx, void* edx, DWORD dwPadding, void* pCommodity) {
		const int nGender = GetCommodityGender(ecx, dwPadding, pCommodity);
		return bAnyGender && nGender >= 0 ? kAnyGender : nGender;
	}

	template <size_t N>
	bool IsCallTo(const DWORD(&calls)[N], DWORD dwTarget) {
		for (const DWORD dwCall : calls) {
			if (*(const BYTE*)dwCall != kCall || dwCall + 5 + *(const DWORD*)(dwCall + 1) != dwTarget) {
				return false;
			}
		}
		return true;
	}

	template <size_t N>
	bool Redirect(const DWORD(&calls)[N], DWORD dwTarget) {
		for (const DWORD dwCall : calls) {
			DWORD* pOffset = (DWORD*)(dwCall + 1);
			DWORD dwProtect;
			if (!VirtualProtect(pOffset, sizeof(DWORD), PAGE_EXECUTE_READWRITE, &dwProtect)) {
				return false;
			}
			*pOffset = dwTarget - (dwCall + 5);
			VirtualProtect(pOffset, sizeof(DWORD), dwProtect, &dwProtect);
			FlushInstructionCache(GetCurrentProcess(), (void*)dwCall, 5);
		}
		return true;
	}
}

namespace CashGender {
	bool Hook() {
		const CashAddresses& a = Addresses();
		get_gender_from_id = reinterpret_cast<int(__cdecl*)(int)>(a.dwGetGender);
		GetCommodityGender = reinterpret_cast<int(__thiscall*)(void*, DWORD, void*)>(a.dwGetCommodityGender);
		IsCashItem = reinterpret_cast<int(__thiscall*)(void*, int)>(a.dwIsCashItem);
		// Nothing is changed unless every place is where it should be
		if (!IsCallTo(a.dwGetGenderCalls, a.dwGetGender) || !IsCallTo(a.dwGetCommodityGenderCalls, a.dwGetCommodityGender) ||
			memcmp((const void*)a.dwIsCashItem, a.isCashCode, sizeof(a.isCashCode)) != 0 ||
			(a.dwIsCashItemName != 0 && memcmp((const void*)a.dwIsCashItemName, kIsCashItemNameCode, sizeof(kIsCashItemNameCode)) != 0)) {
			DEBUG(L"Unable to match the gender checks of the equipment");
			return false;
		}
		return Redirect(a.dwGetGenderCalls, (DWORD)get_gender_from_id_Hook) &&
			Redirect(a.dwGetCommodityGenderCalls, (DWORD)GetCommodityGender_Hook);
	}

	void Enable(bool bEnable) {
		bAnyGender = bEnable;
	}
}
