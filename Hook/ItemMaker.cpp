#include "pch.h"
#include "ItemMaker.h"
#include "Resources/ClientVersion.h"
#include <algorithm>
#include <map>
#include <vector>

namespace {
	// TSingleton<CItemMakerInfo>::ms_pInstance, set in Hook()
	static void** gItemMakerInfoInstance = nullptr;

	// CItemMakerInfo
	const size_t kInfoOffset = 0x00; // ZMap<long, ZRef<ITEM_MAKE_INFO>>, by item
	const size_t kListOffset = 0x18; // ZMap<long, ZList<long>>, the items of every class
	const size_t kHiddenListOffset = 0x30; // The same for hidden recipes, v113 has none

	// The window has this many slots and writes past them without a check
	const size_t kMaxMaterials = 6;
	const DWORD kMaxGems = 4;
	// The same limits as MakerRecipe.java of Frija-v113
	const size_t kMaxRewards = 20;
	const size_t kMaxRows = 0x10000;

	const DWORD kJobs[] = { 1, 2, 4, 8, 16 };
	// The window only asks for the classes above and 0, which is for everyone. A recipe that can't
	// be made any more must still exist, because an open window looks it up without a check
	const DWORD kNoJob = 0x100;

	struct ZLIST {
		DWORD dwVTable;
		DWORD dwUnused;
		DWORD dwCount;
		void* pHead;
		void* pTail;
	};

	struct ITEM_MAKE_INFO {
		DWORD bHide;
		DWORD nItemNum;
		DWORD nReqLevel;
		DWORD nReqSkillLevel;
		DWORD nReqItem;
		DWORD nReqEquip;
		DWORD nTuc;
		DWORD nCatalyst;
		DWORD nMeso;
		ZLIST reqQuest;
		ZLIST recipe;
		ZLIST randomReward;
	};

	struct INFOREF {
		DWORD dwUnused;
		ITEM_MAKE_INFO* p;
	};

	// The client addresses differ per version; the templates below are the same.
	// The Quest/Material elements are two longs (QUEST_CONDITION / RECIPE_INFO in TMS121), the reward three.
	struct MakerAddresses {
		DWORD dwItemMakerInfo;
		DWORD dwListVTable;
		DWORD dwLoad;
		DWORD dwRegister;
		DWORD dwFindInfo;
		DWORD dwInsertInfo;
		DWORD dwFindList;
		DWORD dwInsertList;
		DWORD dwRemoveInfos;
		DWORD dwRemoveLists;
		DWORD dwAllocInfo;
		DWORD dwReleaseInfo;
		DWORD dwAddItem;
		DWORD dwAddQuest;
		DWORD dwAddMaterial;
		DWORD dwAddReward;
	};
	const MakerAddresses kMaker113 = {
		0x00BF60D0, 0x00B15D60, 0x00621E86, 0x00622E42, 0x006241E1, 0x00624235, 0x00624370, 0x006243D0,
		0x0062431F, 0x006244D9, 0x00624092, 0x006240F8, 0x0054B14F, 0x00624127, 0x00624165, 0x006241A3,
	};
	const MakerAddresses kMaker121 = {
		0x00DAA198, 0x00CAAE38, 0x006A0B64, 0x006A1B20, 0x006A2EBF, 0x006A2F13, 0x006A304E, 0x006A30AE,
		0x006A2FFD, 0x006A31B7, 0x006A2D70, 0x006A2DD6, 0x0058FCAA, 0x006A2E05, 0x006A2E43, 0x006A2E81,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const MakerAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kMaker121 : kMaker113;
	}

	// All set in Hook()
	static int(__thiscall* CItemMakerInfo__Load_ItemMakeInfo)(void* ecx) = nullptr;
	// ZMap::GetAt(const long *pKey, ... *pValue), pValue may be null
	static int(__thiscall* FindInfo)(void* ecx, const DWORD* pKey, INFOREF* pValue) = nullptr;
	static void(__thiscall* InsertInfo)(void* ecx, const DWORD* pKey, const INFOREF* pValue) = nullptr;
	static ZLIST* (__thiscall* FindList)(void* ecx, const DWORD* pKey, ZLIST* pValue) = nullptr;
	static void(__thiscall* InsertList)(void* ecx, const DWORD* pKey, const ZLIST* pValue) = nullptr;
	static void(__thiscall* RemoveInfos)(void* ecx) = nullptr;
	static void(__thiscall* RemoveLists)(void* ecx) = nullptr;
	static void(__thiscall* AllocInfo)(INFOREF* ecx) = nullptr;
	static void(__thiscall* ReleaseInfo)(INFOREF* ecx, int nUnused) = nullptr;
	// T *__thiscall ZList<T>::AddTail(ZList<T> *this), returns the new element
	typedef DWORD*(__thiscall* AddTail_t)(ZLIST* ecx);
	static AddTail_t AddItem = nullptr;
	static AddTail_t AddQuest = nullptr;
	static AddTail_t AddMaterial = nullptr;
	static AddTail_t AddReward = nullptr;

	struct PAIR {
		DWORD dwId;
		DWORD dwValue;
	};

	struct REWARD {
		DWORD dwItemId;
		DWORD dwCount;
		DWORD dwWeight;
	};

	struct Recipe {
		DWORD dwItemId = 0;
		bool bEnabled = false;
		DWORD dwJobs = 0; // A bit for each class, 0 is everyone
		DWORD dwReqLevel = 0;
		DWORD dwReqSkillLevel = 0;
		DWORD dwTuc = 0;
		DWORD dwQuantity = 0;
		DWORD dwMeso = 0;
		DWORD dwCatalyst = 0;
		DWORD dwReqItem = 0;
		DWORD dwReqEquip = 0;
		std::vector<PAIR> quests;
		std::vector<PAIR> materials;
		std::vector<REWARD> rewards;
	};

	// Reads a row. Every read fails after the first one that goes past the end
	class Reader {
	public:
		Reader(const BYTE* pData, size_t size) : m_pData(pData), m_size(size) {}

		template <typename T>
		T Read() {
			T value = {};
			if (m_size < sizeof(T)) {
				m_bValid = false;
				m_size = 0;
				return value;
			}
			memcpy(&value, m_pData, sizeof(T));
			m_pData += sizeof(T);
			m_size -= sizeof(T);
			return value;
		}

		// A list with its length in one byte
		template <typename T>
		std::vector<T> ReadList(size_t max) {
			std::vector<T> list;
			const size_t count = Read<BYTE>();
			if (count > max) {
				m_bValid = false;
				return list;
			}
			for (size_t i = 0; i < count; i++) {
				list.push_back(Read<T>());
			}
			return list;
		}

		bool IsValid() const {
			return m_bValid;
		}

	private:
		const BYTE* m_pData;
		size_t m_size;
		bool m_bValid = true;
	};

	static std::vector<BYTE> pending; // The rows of the packets that came so far
	static DWORD dwPendingRows = 0;
	static std::vector<BYTE> applied; // The rows in use. Every change of the channel sends them again
	static std::map<DWORD, Recipe> recipes; // The recipes in use, by item
	static std::map<DWORD, Recipe> added; // Every one that was ever in the client, see kNoJob
	static bool bLoading = false;

	bool Parse(const std::vector<BYTE>& data, DWORD dwRows, std::map<DWORD, Recipe>& result) {
		Reader reader(data.data(), data.size());
		for (DWORD i = 0; i < dwRows && reader.IsValid(); i++) {
			Recipe recipe;
			recipe.dwItemId = reader.Read<DWORD>();
			recipe.bEnabled = reader.Read<BYTE>() != 0;
			if (recipe.bEnabled) {
				recipe.dwJobs = reader.Read<BYTE>();
				recipe.dwReqLevel = reader.Read<BYTE>();
				recipe.dwReqSkillLevel = reader.Read<BYTE>();
				recipe.dwTuc = (std::min)((DWORD)reader.Read<BYTE>(), kMaxGems);
				recipe.dwQuantity = reader.Read<DWORD>();
				recipe.dwMeso = reader.Read<DWORD>();
				recipe.dwCatalyst = reader.Read<DWORD>();
				recipe.dwReqItem = reader.Read<DWORD>();
				recipe.dwReqEquip = reader.Read<DWORD>();
				recipe.quests = reader.ReadList<PAIR>(0xFF);
				recipe.materials = reader.ReadList<PAIR>(kMaxMaterials);
				recipe.rewards = reader.ReadList<REWARD>(kMaxRewards);
			}
			result[recipe.dwItemId] = recipe;
		}
		return reader.IsValid();
	}

	void AddToList(void* pInfo, DWORD dwJob, DWORD dwItemId) {
		void* pLists = (BYTE*)pInfo + kListOffset;
		ZLIST* pList = FindList(pLists, &dwJob, nullptr);
		if (pList == nullptr) {
			const ZLIST empty = { Addresses().dwListVTable };
			InsertList(pLists, &dwJob, &empty);
			pList = FindList(pLists, &dwJob, nullptr);
		}
		if (pList != nullptr) {
			*AddItem(pList) = dwItemId;
		}
	}

	// What the client does with an entry of ItemMake.img
	void Register(void* pInfo, const Recipe& recipe, bool bListed) {
		void* pInfos = (BYTE*)pInfo + kInfoOffset;
		if (FindInfo(pInfos, &recipe.dwItemId, nullptr)) {
			return;
		}
		INFOREF info = {};
		AllocInfo(&info);
		if (info.p == nullptr) {
			return;
		}
		info.p->bHide = 0;
		info.p->nItemNum = recipe.dwQuantity;
		info.p->nReqLevel = recipe.dwReqLevel;
		info.p->nReqSkillLevel = recipe.dwReqSkillLevel;
		info.p->nReqItem = recipe.dwReqItem;
		info.p->nReqEquip = recipe.dwReqEquip;
		info.p->nTuc = recipe.dwTuc;
		info.p->nCatalyst = recipe.dwCatalyst;
		info.p->nMeso = recipe.dwMeso;
		for (const PAIR& quest : recipe.quests) {
			*(PAIR*)AddQuest(&info.p->reqQuest) = quest;
		}
		for (const PAIR& material : recipe.materials) {
			*(PAIR*)AddMaterial(&info.p->recipe) = material;
		}
		for (const REWARD& reward : recipe.rewards) {
			*(REWARD*)AddReward(&info.p->randomReward) = reward;
		}
		InsertInfo(pInfos, &recipe.dwItemId, &info);
		ReleaseInfo(&info, 0);
		if (!bListed) {
			return;
		}
		if (recipe.dwJobs == 0) {
			AddToList(pInfo, 0, recipe.dwItemId);
		}
		for (DWORD dwJob : kJobs) {
			if (recipe.dwJobs & dwJob) {
				AddToList(pInfo, dwJob, recipe.dwItemId);
			}
		}
	}

	// TMS113 int __thiscall CItemMakerInfo::RegisterTargetItem(CItemMakerInfo *this, long nJob, long nTargetItem, _x_com_ptr<IWzProperty> pProp)
	// Once for every entry of ItemMake.img. The function releases pProp, and if it returns 0 the client reads no further
	static int(__thiscall* _CItemMakerInfo__RegisterTargetItem)(void* ecx, DWORD nJob, DWORD nTargetItem, IUnknown* pProp) = nullptr;
	int __fastcall CItemMakerInfo__RegisterTargetItem_Hook(void* ecx, void* edx, DWORD nJob, DWORD nTargetItem, IUnknown* pProp) {
		const auto change = bLoading ? recipes.find(nTargetItem) : recipes.end();
		if (change == recipes.end()) {
			return _CItemMakerInfo__RegisterTargetItem(ecx, nJob, nTargetItem, pProp);
		}
		if (!change->second.bEnabled) {
			return _CItemMakerInfo__RegisterTargetItem(ecx, kNoJob, nTargetItem, pProp);
		}
		Register(ecx, change->second, true); // Here, so that it keeps its place in the list
		if (pProp != nullptr) {
			pProp->Release();
		}
		return 1;
	}

	// Build the recipes again from ItemMake.img with the changes of the server.
	// The window makes its list when it is opened, so an open one shows the old list until then
	void Apply() {
		void* pInfo = *gItemMakerInfoInstance;
		RemoveInfos((BYTE*)pInfo + kInfoOffset);
		RemoveLists((BYTE*)pInfo + kListOffset);
		RemoveLists((BYTE*)pInfo + kHiddenListOffset);
		bLoading = true;
		if (!CItemMakerInfo__Load_ItemMakeInfo(pInfo)) {
			DEBUG(L"Unable to read the recipes of the client again");
		}
		bLoading = false;
		for (const auto& change : recipes) {
			if (change.second.bEnabled) {
				Register(pInfo, change.second, true);
				added[change.first] = change.second;
			}
		}
		for (const auto& old : added) {
			Register(pInfo, old.second, false);
		}
	}

	// Nothing is changed unless every function is where it should be
	bool CheckClient() {
		const MakerAddresses& a = Addresses();
		struct FunctionCheck {
			DWORD dwAddress;
			BYTE code[10];
		};
		const FunctionCheck functions113[] = {
			{ a.dwLoad, { 0xB8, 0xBF, 0x22, 0xAC, 0x00, 0xE8, 0x8C, 0x89, 0x46, 0x00 } },
			{ a.dwRegister, { 0xB8, 0x75, 0x26, 0xAC, 0x00, 0xE8, 0xD0, 0x79, 0x46, 0x00 } },
			{ a.dwFindInfo, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04, 0x00, 0x57, 0x74, 0x2D } },
			{ a.dwInsertInfo, { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04 } },
			{ a.dwFindList, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04, 0x00, 0x57, 0x74, 0x2D } },
			{ a.dwInsertList, { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04 } },
			{ a.dwRemoveInfos, { 0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x77, 0x04, 0x85, 0xF6, 0x74 } },
			{ a.dwRemoveLists, { 0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x77, 0x04, 0x85, 0xF6, 0x74 } },
			{ a.dwAllocInfo, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04, 0x00, 0x74, 0x0B, 0x6A } },
			{ a.dwReleaseInfo, { 0x56, 0x8B, 0x71, 0x04, 0x8D, 0x46, 0xF0, 0xF7, 0xDE, 0x1B } },
			{ a.dwAddItem, { 0x56, 0x8B, 0xF1, 0x6A, 0x00, 0xFF, 0x76, 0x10, 0xE8, 0x27 } },
			{ a.dwAddQuest, { 0x56, 0x8B, 0xF1, 0x6A, 0x00, 0xFF, 0x76, 0x10, 0xE8, 0xA0 } },
			{ a.dwAddMaterial, { 0x56, 0x8B, 0xF1, 0x6A, 0x00, 0xFF, 0x76, 0x10, 0xE8, 0xA1 } },
			{ a.dwAddReward, { 0x56, 0x8B, 0xF1, 0x6A, 0x00, 0xFF, 0x76, 0x10, 0xE8, 0xA2 } },
		};
		const FunctionCheck functions121[] = {
			{ a.dwLoad, { 0xB8, 0xBF, 0xC0, 0xC4, 0x00, 0xE8, 0x8E, 0xC2, 0x56, 0x00 } },
			{ a.dwRegister, { 0xB8, 0x75, 0xC4, 0xC4, 0x00, 0xE8, 0xD2, 0xB2, 0x56, 0x00 } },
			{ a.dwFindInfo, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04, 0x00, 0x57, 0x74, 0x2D } },
			{ a.dwInsertInfo, { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04 } },
			{ a.dwFindList, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04, 0x00, 0x57, 0x74, 0x2D } },
			{ a.dwInsertList, { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04 } },
			{ a.dwRemoveInfos, { 0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x77, 0x04, 0x85, 0xF6, 0x74 } },
			{ a.dwRemoveLists, { 0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x77, 0x04, 0x85, 0xF6, 0x74 } },
			{ a.dwAllocInfo, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04, 0x00, 0x74, 0x0B, 0x6A } },
			{ a.dwReleaseInfo, { 0x56, 0x8B, 0x71, 0x04, 0x8D, 0x46, 0xF0, 0xF7, 0xDE, 0x1B } },
			{ a.dwAddItem, { 0x56, 0x8B, 0xF1, 0x6A, 0x00, 0xFF, 0x76, 0x10, 0xE8, 0x7F } },
			{ a.dwAddQuest, { 0x56, 0x8B, 0xF1, 0x6A, 0x00, 0xFF, 0x76, 0x10, 0xE8, 0x14 } },
			{ a.dwAddMaterial, { 0x56, 0x8B, 0xF1, 0x6A, 0x00, 0xFF, 0x76, 0x10, 0xE8, 0x15 } },
			{ a.dwAddReward, { 0x56, 0x8B, 0xF1, 0x6A, 0x00, 0xFF, 0x76, 0x10, 0xE8, 0x16 } },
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
	static bool bHooked = false;
}

namespace ItemMaker {
	void OnPacket(const BYTE* pData, size_t size) {
		Reader reader(pData, size);
		const DWORD dwTotal = reader.Read<DWORD>();
		const DWORD dwBefore = reader.Read<DWORD>();
		const DWORD dwRows = reader.Read<WORD>();
		if (dwBefore == 0) {
			pending.clear();
			dwPendingRows = 0;
		}
		if (!bHooked || *gItemMakerInfoInstance == nullptr || dwTotal > kMaxRows || dwBefore != dwPendingRows) {
			return;
		}
		pending.insert(pending.end(), pData + kSize, pData + size);
		dwPendingRows += dwRows;
		if (dwPendingRows != dwTotal || pending == applied) {
			return;
		}
		std::map<DWORD, Recipe> fresh;
		if (!Parse(pending, dwTotal, fresh)) {
			DEBUG(L"Unable to read the recipes of the server");
			return;
		}
		recipes.swap(fresh);
		applied.swap(pending);
		Apply();
	}

	bool Hook() {
		const MakerAddresses& a = Addresses();
		gItemMakerInfoInstance = reinterpret_cast<void**>(a.dwItemMakerInfo);
		CItemMakerInfo__Load_ItemMakeInfo = reinterpret_cast<decltype(CItemMakerInfo__Load_ItemMakeInfo)>(a.dwLoad);
		FindInfo = reinterpret_cast<decltype(FindInfo)>(a.dwFindInfo);
		InsertInfo = reinterpret_cast<decltype(InsertInfo)>(a.dwInsertInfo);
		FindList = reinterpret_cast<decltype(FindList)>(a.dwFindList);
		InsertList = reinterpret_cast<decltype(InsertList)>(a.dwInsertList);
		RemoveInfos = reinterpret_cast<decltype(RemoveInfos)>(a.dwRemoveInfos);
		RemoveLists = reinterpret_cast<decltype(RemoveLists)>(a.dwRemoveLists);
		AllocInfo = reinterpret_cast<decltype(AllocInfo)>(a.dwAllocInfo);
		ReleaseInfo = reinterpret_cast<decltype(ReleaseInfo)>(a.dwReleaseInfo);
		AddItem = reinterpret_cast<AddTail_t>(a.dwAddItem);
		AddQuest = reinterpret_cast<AddTail_t>(a.dwAddQuest);
		AddMaterial = reinterpret_cast<AddTail_t>(a.dwAddMaterial);
		AddReward = reinterpret_cast<AddTail_t>(a.dwAddReward);
		if (!CheckClient()) {
			DEBUG(L"Unable to match the recipes of the client");
			return false;
		}
		SADDR(&_CItemMakerInfo__RegisterTargetItem, a.dwRegister);
		bHooked = SHOOK(true, &_CItemMakerInfo__RegisterTargetItem, CItemMakerInfo__RegisterTargetItem_Hook);
		return bHooked;
	}
}
