#include "pch.h"
#include "NewSkill.h"
#include "Resources/ClientVersion.h"
#include "ResMan.h"
#include "SkillCast.h"
#include "SkillFormula.h"
#include "com/com.h"

#include <algorithm>
#include <climits>
#include <iterator>

namespace {
	// TSingleton<CSkillInfo>::ms_pInstance, set in Hook()
	static void** gSkillInfo = nullptr;

	// The client addresses and offsets differ per version; the code below is shared.
	// SKILLENTRY: the IWzProperty "level", one child for every level, at +0x58 / +0x68. The client counts them.
	// CUISkill: ZArray<long>, the skill root of every tab.
	struct NewSkillAddresses {
		size_t nLevelsOffset;
		size_t nTabRootsOffset;
		DWORD dwSkillInfo;
		DWORD dwLoadSkillRoot;
		DWORD dwLoadSkill;
		DWORD dwLoadLevelData; // 0 on TMS121, see the note at SKILLLEVELDATA__LoadLevelData_Hook
		DWORD dwGetSkillRootFromJob;
		DWORD dwSetSkillRootList;
		DWORD dwGetSkillRootVisible;
		DWORD dwGetSkillRoot;
		DWORD dwGetJobName;
		DWORD dwInsertLong;
		DWORD dwFormat;
		DWORD dwConstructBstr;
		DWORD dwAssignBstr;
		DWORD dwDestructBstr;
		DWORD dwTabImageCall;
		DWORD dwEnabledTabs;
		DWORD dwEnabledTabsValue; // The initial value of the enabled-tabs limit
	};
	const NewSkillAddresses kNewSkill113 = {
		0x58, 0x3E0, 0x00BED244, 0x00766D12, 0x0076720C, 0x007690DB, 0x004B3F4C, 0x008C44B4, 0x00766C7F,
		0x00766BE9, 0x004B2DE7, 0x0047552A, 0x004469F4, 0x00403382, 0x00402EBD, 0x00402FA4, 0x008C4733, 0x00BE5FA8, 5,
	};
	const NewSkillAddresses kNewSkill121 = {
		0x68, 0x9B4, 0x00D9FB58, 0x008231C1, 0x008236BB, 0, 0x004D2F2D, 0x009E82D9, 0x0082312E,
		0x00823098, 0x004D16ED, 0x0048B7A2, 0x00450072, 0x004033D8, 0x00442CB2, 0x004033EA, 0x009E8779, 0x00D985E8, 7,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const NewSkillAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kNewSkill121 : kNewSkill113;
	}

	const int kMaxLevel = 200;
	const int kMaxTabImage = 4; // UI/UIWindow.img/Skill/Tab has 0 to 4

	struct SKILLREF {
		DWORD dwUnused;
		BYTE* pEntry; // SKILLENTRY
	};

	// The data of a Ztl_bstr_t
	struct BstrData {
		const wchar_t* sWide;
		const char* sNarrow;
		LONG nRefCount;
	};

	// All set in Hook()
	static int(__thiscall* _CSkillInfo__LoadSkillRoot)(void* ecx, int nRoot, IWzProperty* pRoot, IWzProperty* pStrings) = nullptr;
	static SKILLREF* (__thiscall* _CSkillInfo__LoadSkill)(void* ecx, SKILLREF* pResult, int nSkillID, IWzProperty* pSkill, IWzProperty* pStrings) = nullptr;
	static int(__thiscall* _SKILLLEVELDATA__LoadLevelData)(BstrData** ecx, int nSkillID, IWzProperty* pLevel, int nLevel, IWzProperty* pStrings) = nullptr;
	static void(__cdecl* _get_skill_root_from_job)(int nJob, void* aRoot) = nullptr;
	static void(__thiscall* _CUISkill__SetSkillRootList)(void* ecx) = nullptr;
	static void(__thiscall* _CSkillInfo__GetSkillRootVisible)(void* ecx, int nRoot, void* pCharacter, void* pResult) = nullptr;
	static void* (__thiscall* CSkillInfo__GetSkillRoot)(void* ecx, int nRoot) = nullptr;
	static const char* (__cdecl* GetJobName)(int nJob) = nullptr;
	static int* (__thiscall* InsertLong)(void* ecx, int nIndex) = nullptr;
	static void* (__cdecl* Format)(void* pString, const char* sFormat, ...) = nullptr;
	static BstrData** (__thiscall* ConstructBstr)(BstrData** ecx, const wchar_t* sText) = nullptr;
	static BstrData** (__thiscall* AssignBstr)(BstrData** ecx, BstrData* const* pOther) = nullptr;
	static void(__thiscall* DestructBstr)(BstrData** ecx) = nullptr;

	// In LoadSkillRoot: a skill that isn't of this root or that can't be read ends the client. Both jumps go to the next skill instead
	struct SkipJump {
		DWORD dwAddress;
		BYTE code[2];
		DWORD dwOld;
		DWORD dwNew;
	};
	const SkipJump kSkipJumps113[] = {
		{ 0x00766FE0, { 0x0F, 0x85 }, 0x0076712E, 0x007670FE },
		{ 0x0076709B, { 0x0F, 0x84 }, 0x00767143, 0x007670D8 },
	};
	const SkipJump kSkipJumps121[] = {
		{ 0x0082348F, { 0x0F, 0x85 }, 0x008235DD, 0x008235AD },
		{ 0x0082354A, { 0x0F, 0x84 }, 0x008235F2, 0x00823587 },
	};
	const SkipJump* SkipJumps(size_t& nJumps) {
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			nJumps = _countof(kSkipJumps121);
			return kSkipJumps121;
		}
		nJumps = _countof(kSkipJumps113);
		return kSkipJumps113;
	}

	static int nTabJob = 0; // The job of the last list of roots
	static std::vector<int> tabImages; // For the tabs of a job that the client doesn't know

	// A property that is calculated when the client asks for it. It only uses get_item and get_count
	class CalculatedProperty : public IWzProperty {
	public:
		STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
			if (ppv == nullptr) {
				return E_POINTER;
			}
			if (riid != __uuidof(IUnknown) && riid != __uuidof(IWzSerialize) && riid != __uuidof(IWzProperty)) {
				*ppv = nullptr;
				return E_NOINTERFACE;
			}
			*ppv = static_cast<IWzProperty*>(this);
			AddRef();
			return S_OK;
		}
		STDMETHOD_(ULONG, AddRef)() override {
			return InterlockedIncrement(&m_nRefCount);
		}
		STDMETHOD_(ULONG, Release)() override {
			const LONG nRefCount = InterlockedDecrement(&m_nRefCount);
			if (nRefCount == 0) {
				delete this;
			}
			return nRefCount;
		}
		STDMETHOD(get_persistentUOL)(const wchar_t**) override { return E_NOTIMPL; }
		STDMETHOD(raw_Serialize)(IWzArchive*) override { return E_NOTIMPL; }
		STDMETHOD(put_item)(const wchar_t*, tagVARIANT) override { return E_NOTIMPL; }
		STDMETHOD(get__NewEnum)(IUnknown**) override { return E_NOTIMPL; }
		STDMETHOD(raw_Add)(const wchar_t*, tagVARIANT, tagVARIANT) override { return E_NOTIMPL; }
		STDMETHOD(raw_Remove)(const wchar_t*) override { return E_NOTIMPL; }
		STDMETHOD(raw_Import)(const wchar_t*) override { return E_NOTIMPL; }

	protected:
		virtual ~CalculatedProperty() = default;

	private:
		LONG m_nRefCount = 1;
	};

	// Reads as level/<n> of an old skill, from the formulas in "common"
	class __declspec(uuid("5b0f6a52-7c1e-4d0b-9a63-2f4e8c71d9a4")) SkillLevel : public CalculatedProperty {
	public:
		SkillLevel(IWzProperty* pCommon, int nLevel) : m_pCommon(pCommon), m_nLevel(nLevel) {}

		// Null for a property of the client. dynamic_cast can't be used, because those have no type information
		static SkillLevel* From(IWzProperty* pProperty) {
			void* pResult = nullptr;
			if (pProperty == nullptr || FAILED(pProperty->QueryInterface(__uuidof(SkillLevel), &pResult)) || pResult == nullptr) {
				return nullptr;
			}
			SkillLevel* pLevel = static_cast<SkillLevel*>(pResult);
			pLevel->Release(); // The caller has a reference
			return pLevel;
		}

		STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
			if (ppv != nullptr && riid == __uuidof(SkillLevel)) {
				*ppv = this;
				AddRef();
				return S_OK;
			}
			return CalculatedProperty::QueryInterface(riid, ppv);
		}

		STDMETHOD(get_count)(unsigned int* pCount) override {
			return m_pCommon->get_count(pCount);
		}
		STDMETHOD(get_item)(const wchar_t* sName, tagVARIANT* pResult) override {
			if (sName == nullptr || pResult == nullptr) {
				return E_POINTER;
			}
			VariantInit(pResult);
			if (wcscmp(sName, L"hs") == 0) {
				// The name of the description in String/Skill.img. It has one for all levels, LoadLevelData_Hook puts the numbers in
				pResult->bstrVal = SysAllocString(L"h");
				pResult->vt = VT_BSTR;
				return S_OK;
			}
			// The client would look for images in level/<n>, which doesn't exist
			for (const wchar_t* sImage : { L"hit", L"ball", L"action" }) {
				if (wcscmp(sName, sImage) == 0) {
					return S_OK;
				}
			}
			_variant_t value;
			if (FAILED(m_pCommon->get_item(_bstr_t(sName), &value))) {
				return S_OK; // Missing
			}
			int nValue;
			if (value.vt == VT_BSTR && SkillFormula::Calculate(value.bstrVal, m_nLevel, nValue)) {
				value = (long)nValue;
			}
			if (value.vt == VT_I4 && wcscmp(sName, L"mastery") == 0) {
				value = SkillFormula::ToOldMastery(value.lVal);
			}
			*pResult = value.Detach();
			return S_OK;
		}

		std::wstring Describe(const wchar_t* sText) const {
			return SkillFormula::Describe(sText, [this](const std::wstring& sName, std::wstring& sValue) {
				_variant_t value;
				if (FAILED(m_pCommon->get_item(_bstr_t(sName.c_str()), &value))) {
					return false;
				}
				int nValue;
				if (value.vt == VT_BSTR && SkillFormula::Calculate(value.bstrVal, m_nLevel, nValue)) {
					sValue = std::to_wstring(nValue);
					return true;
				}
				if (value.vt == VT_EMPTY || value.vt == VT_UNKNOWN || value.vt == VT_DISPATCH || FAILED(VariantChangeType(&value, &value, 0, VT_BSTR))) {
					return false;
				}
				sValue = value.bstrVal != nullptr ? value.bstrVal : L"";
				return true;
			});
		}

	private:
		const IWzPropertyPtr m_pCommon;
		const int m_nLevel;
	};

	// Reads as "level" of an old skill
	class SkillLevels : public CalculatedProperty {
	public:
		SkillLevels(IWzProperty* pCommon, int nMaxLevel) : m_pCommon(pCommon), m_nMaxLevel(nMaxLevel) {}

		STDMETHOD(get_count)(unsigned int* pCount) override {
			if (pCount == nullptr) {
				return E_POINTER;
			}
			*pCount = m_nMaxLevel;
			return S_OK;
		}
		STDMETHOD(get_item)(const wchar_t* sName, tagVARIANT* pResult) override {
			if (sName == nullptr || pResult == nullptr) {
				return E_POINTER;
			}
			VariantInit(pResult);
			const int nLevel = _wtoi(sName);
			if (nLevel >= 1 && nLevel <= m_nMaxLevel) {
				pResult->punkVal = new SkillLevel(m_pCommon, nLevel);
				pResult->vt = VT_UNKNOWN;
			}
			return S_OK;
		}

	private:
		const IWzPropertyPtr m_pCommon;
		const int m_nMaxLevel;
	};

	int GetMaxLevel(IWzProperty* pCommon) {
		_variant_t value;
		if (FAILED(pCommon->get_item(_bstr_t(L"maxLevel"), &value))) {
			return 1;
		}
		int nMaxLevel = 0;
		if (value.vt != VT_BSTR || !SkillFormula::Calculate(value.bstrVal, 1, nMaxLevel)) {
			nMaxLevel = value.vt != VT_EMPTY && SUCCEEDED(VariantChangeType(&value, &value, 0, VT_I4)) ? value.lVal : 1;
		}
		return max(1, min(kMaxLevel, nMaxLevel));
	}

	// Every image in Skill.wz is loaded at startup. Newer clients have images without skills, such as Recipe_9200 and Attacktype,
	// and a single one that can't be read ended the client with a message about wrong game data
	int __fastcall CSkillInfo__LoadSkillRoot_Hook(void* ecx, void* edx, int nRoot, IWzProperty* pRoot, IWzProperty* pStrings) {
		if (ResMan::GetProperty(pRoot, L"info") == nullptr || ResMan::GetProperty(pRoot, L"skill") == nullptr) {
			// The function releases its arguments
			if (pRoot != nullptr) {
				pRoot->Release();
			}
			if (pStrings != nullptr) {
				pStrings->Release();
			}
			return TRUE;
		}
		try {
			return _CSkillInfo__LoadSkillRoot(ecx, nRoot, pRoot, pStrings);
		}
		catch (...) {
			DEBUG(L"Unable to load the skills of " + std::to_wstring(nRoot));
			return TRUE;
		}
	}

	SKILLREF* __fastcall CSkillInfo__LoadSkill_Hook(void* ecx, void* edx, SKILLREF* pResult, int nSkillID, IWzProperty* pSkill, IWzProperty* pStrings) {
		const IWzPropertyPtr pCommon = ResMan::GetProperty(pSkill, L"common"); // The function releases pSkill
		SkillCast::Add(nSkillID, pSkill);
		try {
			_CSkillInfo__LoadSkill(ecx, pResult, nSkillID, pSkill, pStrings);
		}
		catch (...) {
			DEBUG(L"Unable to load the skill " + std::to_wstring(nSkillID));
			pResult->pEntry = nullptr; // LoadSkillRoot leaves it out
			return pResult;
		}
		if (pCommon != nullptr && pResult->pEntry != nullptr) {
			IWzProperty*& pLevels = *reinterpret_cast<IWzProperty**>(pResult->pEntry + Addresses().nLevelsOffset);
			if (pLevels == nullptr) {
				pLevels = new SkillLevels(pCommon, GetMaxLevel(pCommon)); // The skill releases it
			}
		}
		return pResult;
	}

	// The client loads a level when it is needed for the first time, and keeps it.
	// On TMS121 there is no per-level load function to hook (CSkillInfo::LoadLevelData loads the whole array with
	// the loop inlined), so the description of a common-formula skill keeps the client's own text there; the
	// calculated values still come from SkillLevel::get_item above.
	int __fastcall SKILLLEVELDATA__LoadLevelData_Hook(BstrData** ecx, void* edx, int nSkillID, IWzProperty* pLevel, int nLevel, IWzProperty* pStrings) {
		const IWzPropertyPtr pKeep(pLevel); // The function releases it
		const int nResult = _SKILLLEVELDATA__LoadLevelData(ecx, nSkillID, pLevel, nLevel, pStrings);
		const SkillLevel* pSkillLevel = SkillLevel::From(pKeep);
		if (pSkillLevel != nullptr && *ecx != nullptr && (*ecx)->sWide != nullptr) {
			const std::wstring sText = pSkillLevel->Describe((*ecx)->sWide);
			BstrData* pText = nullptr;
			ConstructBstr(&pText, sText.c_str());
			AssignBstr(ecx, &pText);
			DestructBstr(&pText);
		}
		return nResult;
	}

	bool HasRoot(int nRoot) {
		return gSkillInfo != nullptr && CSkillInfo__GetSkillRoot(*gSkillInfo, nRoot) != nullptr;
	}

	// The beginner has a root of its own in the newer jobs. The same as in TMS149, with some that came later
	int GetBeginnerRoot(int nJob) {
		const struct {
			int nJobs; // job / 100
			int nRoot;
		} roots[] = { { 22, 2001 }, { 23, 2002 }, { 24, 2003 }, { 25, 2005 }, { 27, 2004 }, { 31, 3001 }, { 36, 3002 } };
		if (nJob % 1000 < 10) {
			return nJob;
		}
		for (const auto& root : roots) {
			if (nJob / 100 == root.nJobs) {
				return root.nRoot;
			}
		}
		return nJob / 1000 * 1000;
	}

	int GetFirstRoot(int nJob) {
		if (nJob / 10 == 53 || nJob == 501) {
			return 501; // Cannoneer
		}
		if (nJob / 10 == 57 || nJob == 508) {
			return 508; // Jett
		}
		return nJob / 100 * 100;
	}

	// The client gives a job without a name no tabs, and nobody more than the fourth job.
	// Dual Blade has 430 to 434 and Evan 2210 to 2218. 800 to 910 are the managers, who stay as they are
	bool IsNewJob(int nJob) {
		return nJob % 1000 >= 100 && nJob / 100 != 8 && nJob / 100 != 9 && (nJob % 10 > 2 || GetJobName(nJob) == nullptr);
	}

	void __cdecl get_skill_root_from_job_Hook(int nJob, void* aRoot) {
		nTabJob = nJob;
		if (!IsNewJob(nJob)) {
			_get_skill_root_from_job(nJob, aRoot);
			return;
		}
		// Only what is in Skill.wz, because the client doesn't check it later
		const auto add = [aRoot](int nRoot) {
			if (HasRoot(nRoot)) {
				*InsertLong(aRoot, -1) = nRoot;
			}
		};
		add(GetFirstRoot(nJob));
		if (nJob % 100 >= 10) {
			for (int nRoot = nJob / 10 * 10; nRoot <= nJob; nRoot++) {
				add(nRoot);
			}
		}
	}

	// The numbers on the tabs. Dual Blade has two of the second and third job, like in the newer clients
	int GetTabImage(int nRoot) {
		if (nRoot % 1000 < 10) {
			return 0;
		}
		if (nRoot % 100 < 10) {
			return 1;
		}
		return min(kMaxTabImage, 2 + (nRoot / 10 == 43 ? nRoot % 10 / 2 : nRoot % 10));
	}

	void __fastcall CUISkill__SetSkillRootList_Hook(void* ecx, void* edx) {
		_CUISkill__SetSkillRootList(ecx);
		tabImages.clear();
		int* pRoots = *reinterpret_cast<int**>((BYTE*)ecx + Addresses().nTabRootsOffset);
		if (pRoots == nullptr) {
			return;
		}
		// The first tab is always the beginner
		const int nBeginner = GetBeginnerRoot(nTabJob);
		if (nBeginner != pRoots[0] && HasRoot(nBeginner)) {
			pRoots[0] = nBeginner;
		}
		if (IsNewJob(nTabJob)) {
			std::transform(pRoots, pRoots + pRoots[-1], std::back_inserter(tabImages), GetTabImage); // The number of elements is in front of the first one
		}
	}

	void* __cdecl FormatTabImage_Hook(void* pString, const char* sFormat, int nTab) {
		const int nImage = nTab < (int)tabImages.size() ? tabImages[nTab] : min(nTab, kMaxTabImage);
		return Format(pString, sFormat, nImage);
	}

	// A root that is missing would end the client, for example the beginner of a newer job
	void __fastcall CSkillInfo__GetSkillRootVisible_Hook(void* ecx, void* edx, int nRoot, void* pCharacter, void* pResult) {
		_CSkillInfo__GetSkillRootVisible(ecx, HasRoot(nRoot) ? nRoot : 0, pCharacter, pResult);
	}

	bool IsCall(DWORD dwCall, DWORD dwTarget) {
		return *(const BYTE*)dwCall == 0xE8 && *(const DWORD*)(dwCall + 1) == dwTarget - (dwCall + 5);
	}

	bool Write(DWORD dwAddress, DWORD dwValue) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, sizeof(dwValue), PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)dwAddress = dwValue;
		VirtualProtect((void*)dwAddress, sizeof(dwValue), dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (const void*)dwAddress, sizeof(dwValue));
		return true;
	}

	// Nothing is changed unless everything is where it should be
	bool CheckClient() {
		const NewSkillAddresses& a = Addresses();
		struct FunctionCheck {
			DWORD dwAddress;
			BYTE code[12];
		};
		const FunctionCheck functions113[] = {
			{ a.dwLoadLevelData, { 0xB8, 0x3B, 0xB1, 0xAD, 0x00, 0xE8, 0x37, 0x17, 0x32, 0x00, 0x81, 0xEC } },
			{ a.dwLoadSkill, { 0xB8, 0x6B, 0xAD, 0xAD, 0x00, 0xE8, 0x06, 0x36, 0x32, 0x00, 0x81, 0xEC } },
			{ a.dwLoadSkillRoot, { 0xB8, 0x16, 0xAA, 0xAD, 0x00, 0xE8, 0x00, 0x3B, 0x32, 0x00, 0x81, 0xEC } },
			{ a.dwGetSkillRootFromJob, { 0x53, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10, 0x57, 0xE8, 0x8E, 0xEE, 0xFF } },
			{ a.dwSetSkillRootList, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x53, 0x56, 0x57, 0x8D, 0x45, 0xF8, 0x8B } },
			{ a.dwGetSkillRootVisible, { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56, 0x57, 0xFF, 0x75, 0x08, 0x89, 0x4D } },
			{ a.dwGetSkillRoot, { 0xB8, 0x40, 0xA9, 0xAD, 0x00, 0xE8, 0x29, 0x3C, 0x32, 0x00, 0x51, 0x51 } },
			{ a.dwGetJobName, { 0xB8, 0x6C, 0xC4, 0xAA, 0x00, 0xE8, 0x2B, 0x7A, 0x5D, 0x00, 0x83, 0xEC } },
			{ a.dwInsertLong, { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x8B, 0xD9, 0x8B, 0x03, 0x85, 0xC0, 0x56 } },
			{ a.dwAssignBstr, { 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C, 0x8B, 0x07, 0x85, 0xC0, 0x8B, 0xF1 } },
			{ a.dwConstructBstr, { 0x56, 0xFF, 0x74, 0x24, 0x08, 0x8B, 0xF1, 0xE8, 0xF4, 0xF8, 0xFF, 0xFF } },
			{ a.dwDestructBstr, { 0x56, 0x8B, 0xF1, 0x8B, 0x0E, 0x85, 0xC9, 0x74, 0x08, 0xE8, 0xFD, 0x00 } },
		};
		const FunctionCheck functions121[] = {
			{ a.dwLoadSkill, { 0xB8, 0x22, 0x73, 0xC6, 0x00, 0xE8, 0x37, 0x97, 0x3E, 0x00, 0x81, 0xEC } },
			{ a.dwLoadSkillRoot, { 0xB8, 0xF6, 0x6E, 0xC6, 0x00, 0xE8, 0x31, 0x9C, 0x3E, 0x00, 0x81, 0xEC } },
			{ a.dwGetSkillRootFromJob, { 0x53, 0x55, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x14, 0x57, 0xE8, 0xB2, 0xE7 } },
			{ a.dwSetSkillRootList, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x53, 0x56, 0x57, 0x8D, 0x45, 0xF8, 0x8B } },
			{ a.dwGetSkillRootVisible, { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56, 0x57, 0xFF, 0x75, 0x08, 0x89, 0x4D } },
			{ a.dwGetSkillRoot, { 0xB8, 0x20, 0x6E, 0xC6, 0x00, 0xE8, 0x5A, 0x9D, 0x3E, 0x00, 0x51, 0x51 } },
			{ a.dwGetJobName, { 0xB8, 0x88, 0x1C, 0xC3, 0x00, 0xE8, 0x05, 0xB7, 0x73, 0x00, 0x83, 0xEC } },
			{ a.dwInsertLong, { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56, 0x8B, 0xF1, 0x8B, 0x06, 0x85, 0xC0 } },
			{ a.dwAssignBstr, { 0x56, 0xFF, 0x74, 0x24, 0x08, 0x8B, 0xF1, 0xE8, 0x33, 0x00, 0xFC, 0xFF } },
			{ a.dwConstructBstr, { 0x56, 0xFF, 0x74, 0x24, 0x08, 0x8B, 0xF1, 0xE8, 0x5A, 0xF8, 0xFF, 0xFF } },
			{ a.dwDestructBstr, { 0x56, 0x8B, 0xF1, 0x8B, 0x0E, 0x85, 0xC9, 0x74, 0x08, 0xE8, 0x03, 0xFB } },
		};
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		const FunctionCheck* functions = bIs121 ? functions121 : functions113;
		const size_t nFunctions = bIs121 ? _countof(functions121) : _countof(functions113);
		for (size_t i = 0; i < nFunctions; i++) {
			if (memcmp((const void*)functions[i].dwAddress, functions[i].code, sizeof(functions[i].code)) != 0) {
				return false;
			}
		}
		size_t nJumps = 0;
		const SkipJump* jumps = SkipJumps(nJumps);
		for (size_t i = 0; i < nJumps; i++) {
			const SkipJump& jump = jumps[i];
			if (memcmp((const void*)jump.dwAddress, jump.code, sizeof(jump.code)) != 0 ||
				*(const DWORD*)(jump.dwAddress + 2) != jump.dwOld - (jump.dwAddress + 6)) {
				return false;
			}
		}
		return IsCall(a.dwTabImageCall, a.dwFormat) && *(const DWORD*)a.dwEnabledTabs == (int)a.dwEnabledTabsValue;
	}
}

namespace NewSkill {
	bool Hook() {
		const NewSkillAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		gSkillInfo = reinterpret_cast<void**>(a.dwSkillInfo);
		CSkillInfo__GetSkillRoot = reinterpret_cast<decltype(CSkillInfo__GetSkillRoot)>(a.dwGetSkillRoot);
		GetJobName = reinterpret_cast<decltype(GetJobName)>(a.dwGetJobName);
		InsertLong = reinterpret_cast<decltype(InsertLong)>(a.dwInsertLong);
		Format = reinterpret_cast<decltype(Format)>(a.dwFormat);
		ConstructBstr = reinterpret_cast<decltype(ConstructBstr)>(a.dwConstructBstr);
		AssignBstr = reinterpret_cast<decltype(AssignBstr)>(a.dwAssignBstr);
		DestructBstr = reinterpret_cast<decltype(DestructBstr)>(a.dwDestructBstr);
		if (!CheckClient()) {
			DEBUG(L"Unable to match the skill data of the client");
			return false;
		}
		bool ok = true;
		size_t nJumps = 0;
		const SkipJump* jumps = SkipJumps(nJumps);
		for (size_t i = 0; i < nJumps; i++) {
			const SkipJump& jump = jumps[i];
			ok = Write(jump.dwAddress + 2, jump.dwNew - (jump.dwAddress + 6)) && ok;
		}
		ok = Write(a.dwTabImageCall + 1, (DWORD)FormatTabImage_Hook - (a.dwTabImageCall + 5)) && ok;
		ok = Write(a.dwEnabledTabs, INT_MAX) && ok;
		SADDR(&_CSkillInfo__LoadSkillRoot, a.dwLoadSkillRoot);
		SADDR(&_CSkillInfo__LoadSkill, a.dwLoadSkill);
		SADDR(&_get_skill_root_from_job, a.dwGetSkillRootFromJob);
		SADDR(&_CUISkill__SetSkillRootList, a.dwSetSkillRootList);
		SADDR(&_CSkillInfo__GetSkillRootVisible, a.dwGetSkillRootVisible);
		bool hooked = SHOOK(true, &_CSkillInfo__LoadSkillRoot, CSkillInfo__LoadSkillRoot_Hook) &&
			SHOOK(true, &_CSkillInfo__LoadSkill, CSkillInfo__LoadSkill_Hook) &&
			SHOOK(true, &_get_skill_root_from_job, get_skill_root_from_job_Hook) &&
			SHOOK(true, &_CUISkill__SetSkillRootList, CUISkill__SetSkillRootList_Hook) &&
			SHOOK(true, &_CSkillInfo__GetSkillRootVisible, CSkillInfo__GetSkillRootVisible_Hook);
		if (!bIs121) {
			SADDR(&_SKILLLEVELDATA__LoadLevelData, a.dwLoadLevelData);
			hooked = SHOOK(true, &_SKILLLEVELDATA__LoadLevelData, SKILLLEVELDATA__LoadLevelData_Hook) && hooked;
		}
		return hooked && ok;
	}
}
