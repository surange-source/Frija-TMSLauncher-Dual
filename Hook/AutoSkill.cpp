#include "pch.h"
#include "AutoSkill.h"
#include "Preference.h"
#include "ResMan.h"

#include <algorithm>
#include <map>
#include <set>

#include "Resources/Config.h"
#include "Resources/ClientVersion.h"

namespace {
	// The skills that last for a while and are used on the player or the party: buffs, weapon boosters, transformations and
	// summons. Without the ones that restrict the player (dark sight, energy charge), that are for attacking (homing beacon)
	// or that ride something. Sorted
	const DWORD kSkills[] = {
		1001, 1002, 1005,
		1001003,
		1101004, 1101005, 1101006, 1101007,
		1111002,
		1121000, 1121002, 1121010,
		1201004, 1201005, 1201007,
		1211003, 1211004, 1211005, 1211006, 1211007, 1211008,
		1221000, 1221002, 1221003, 1221004,
		1301004, 1301005, 1301006, 1301007,
		1311008,
		1321000, 1321002, 1321007,
		2001002, 2001003,
		2101001,
		2111005,
		2121000, 2121002, 2121004, 2121005,
		2201001,
		2211005,
		2221000, 2221002, 2221004, 2221005,
		2301003, 2301004,
		2311003, 2311006,
		2321000, 2321002, 2321003, 2321004, 2321005,
		3001003,
		3101002, 3101004,
		3111002, 3111005,
		3121000, 3121002, 3121006, 3121007, 3121008,
		3201002, 3201004,
		3211002, 3211005,
		3221000, 3221002, 3221005, 3221006,
		4101003, 4101004,
		4111001, 4111002,
		4121000, 4121006,
		4201002, 4201003,
		4211003, 4211005,
		4221000,
		5101006,
		5111005,
		5121000, 5121003, 5121009,
		5201003,
		5211001, 5211002,
		5220002, 5221000,
		9001001, 9001002, 9001003, 9001008,
		10001001, 10001002, 10001005,
		11001001, 11001004,
		11101001, 11101002, 11101003,
		11111001, 11111007,
		12001001, 12001002, 12001004,
		12101000, 12101004, 12101005,
		12111004,
		13001002, 13001004,
		13101001, 13101002, 13101003,
		13111004, 13111005,
		14001005,
		14101002, 14101003,
		14111000,
		15001004,
		15101002, 15101006,
		15111002, 15111005, 15111006,
		20001001, 20001002, 20001005,
		21001003,
		21100005, 21101003,
		21111001, 21111005,
		21120007, 21121000, 21121003,
	};

	// UI2.wz. The place is the one of UI/UIWindow.img/Skill/recommend/0 in a row, plus the difference of the two origins,
	// so the button doesn't cover the thumb of a recommended skill
	// The button pictures: in the UI2.wz of TMS113 (UIWindowNew), on TMS121 in the original UI.wz under Stat
	const wchar_t* const kButtonPaths[] = { L"UI/UIWindowNew.img/Skill/BtAuto/", L"UI/UIWindow.img/Stat/BtAuto/", L"UI/UIWindow.img/Skill/BtAuto/" };
	const int kButtonX = 65;
	const int kButtonY = 116; // In the first row
	// The clickable area, set from the loaded picture in LoadImages (49x18 on TMS113, larger on TMS121)
	int nButtonWidth = 49;
	int nButtonHeight = 18;
	const int kRowHeight = 40;
	const int kRowCount = 4;
	// CUISkillEx (TMS121): CUISkillEx::Draw lays the skills out in two columns (nLeft 45/170, the recommend
	// mark at nLeft-4) and two rows (nTop 237/277, the icons at nTop-21); the scrollbar counts rows,
	// so the cell (row, col) is the element 2*scroll + 2*row + col
	const int kButtonXEx = 41;
	const int kButtonYEx = 216;
	const int kSkillColWidthEx = 125;

	const DWORD kCheckInterval = 200; // Milliseconds
	const DWORD kCastInterval = 1000;
	const DWORD kEnterDelay = 2000; // After entering a map
	const DWORD kPauseLength = 1000; // Without an update, the player wasn't in a map
	const int kEarly = 3000; // The icon of the client starts to blink here
	// Between two tries of a skill that the client or the server refuses, for example with the wrong weapon
	const DWORD kRetryDelays[] = { 2000, 2000, 5000, 15000, 30000 };

	// The singletons, offsets and function addresses differ per version; the code below is shared.
	// dwFuncKey is the CSequencedKeyMan singleton in both versions (not CFuncKeyMappedMan).
	struct AutoSkillAddresses {
		DWORD dwUserLocal;
		DWORD dwContext;
		DWORD dwSkillInfo;
		DWORD dwSkillWindow;
		DWORD dwMacro;
		DWORD dwFuncKey;
		DWORD dwModalDialog;
		size_t nFuncKeyBusyOffset;
		size_t nTownOffset; // CField, info/town of the map
		size_t nMorphOffset; // CUserLocal
		size_t nRidingOffset; // CUserLocal: avatar + its riding vehicle field
		size_t nCharacterIdOffset; // CUserLocal
		size_t nPreparedSkillOffset; // CUserLocal, a skill whose key is held
		size_t nCharacterDataOffset; // CWvsContext
		size_t nBasicStatOffset;
		size_t nSecondaryStatOffset;
		size_t nIconsOffset; // CWvsContext: CTemporaryStatView
		size_t nCooldownsOffset; // CWvsContext: ZMap<long, unsigned short, long>
		size_t nIconTimeOffset; // TEMPORARY_STAT: time left
		size_t nCooltimeOffset; // SKILLLEVELDATA: cooltime, 0 to skip
		size_t nCooltimeChecksumOffset;
		size_t nScrollBarOffset; // CUISkill
		size_t nSkillsOffset; // CUISkill: the skills of the open tab
		DWORD dwDoActiveSkill;
		DWORD dwIsImmovable;
		DWORD dwIsHidden;
		DWORD dwIsWindWalk;
		DWORD dwIsSealed;
		DWORD dwIsAttracted;
		DWORD dwGetOneTimeAction;
		DWORD dwGetField;
		DWORD dwCanSendExclRequest;
		DWORD dwGetSkillLevel;
		DWORD dwCheckConsume;
		DWORD dwGetLevelData;
		DWORD dwSecureRead;
		DWORD dwGetCooldown; // ZMap<long, unsigned short, long>::GetAt, 0 on TMS121 (looked up directly)
		DWORD dwHash; // The ZMap hash helper, TMS121 only
		DWORD dwGetCanvas;
		DWORD dwInvalidateRect;
		DWORD dwPlaySound;
		DWORD dwChatLog;
		DWORD dwDrawSlot;
		DWORD dwMouseButtonSlot;
		DWORD dwMouseMoveSlot;
		DWORD dwMouseEnterSlot;
		DWORD dwUpdateSlot;
		DWORD dwDraw;
		DWORD dwMouseButton;
		DWORD dwMouseMove;
		DWORD dwMouseEnter;
		DWORD dwUpdate;
		size_t nVecCtrlOffset; // CUserLocal: the CVecCtrl interface pointer
		size_t nVecCtrlInterfaceOffset; // CVecCtrl: from the interface to the object
		DWORD dwIsUserFlying; // CVecCtrlUser::IsUserFlying, only checked on TMS121
		// CUISkillEx, the extended skill window of TMS121, has its own vtable and skills offset
		DWORD dwDrawExSlot;
		DWORD dwMouseButtonExSlot;
		DWORD dwMouseMoveExSlot;
		DWORD dwMouseEnterExSlot;
		DWORD dwDrawEx;
		DWORD dwMouseButtonEx;
		DWORD dwMouseMoveEx;
		size_t nSkillsOffsetEx;
		DWORD dwVTableSkillEx;
	};
	const AutoSkillAddresses kAuto113 = {
		0x00BF16E8, 0x00BED280, 0x00BED244, 0x00BF6288, 0x00BF1934, 0x00BF1938, 0x00BED278,
		0x3C, 0x14C, 0x350, 0x36C, 0xF04, 0x27A4,
		0x2084, 0x2088, 0x2100, 0x2D74, 0x3464,
		0x38, 0x1BC, 0x1C4, 0x3F0, 0x424,
		0x009863AF, 0x0097E661, 0x004FE6BE, 0x004FE6DD, 0x00965A09, 0x00965A28, 0x00452E67, 0x00437EED,
		0x00487707, 0x0076B36D, 0x0076DE6C, 0x0076AB9A, 0x00416E9C, 0x004F5EDE, 0,
		0x00427A28, 0x009FC3E8, 0x009A9775, 0x00493429,
		0x00B2178C, 0x00B2171C, 0x00B21720, 0x00B21728, 0x00B22778,
		0x008C36E7, 0x008C2DC8, 0x008C2D29, 0x0094517D, 0x00964562,
		0xF00, 0xC, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	};
	const AutoSkillAddresses kAuto121 = {
		0x00DA4014, 0x00D9FB50, 0x00D9FB58, 0x00DAA4A0, 0x00DA4270, 0x00DA4274, 0x00D9FB94,
		0x3C, 0x16C, 0x3E0, 0x400, 0x1704, 0x3680,
		0x209C, 0x20A0, 0x2118, 0x33BC, 0x3BA4, // CWvsContext: m_pCharacterData.p, m_basicStat, m_secondaryStat (types + GetCharacterData disasm)
		0x3C, 0x214, 0x21C, 0x9C4, 0x9F8,
		0x00AD933A, 0x00ACF77B, 0x0052BCEC, 0x0052BD0B, 0x00AAD16E, 0x00AAD18D, 0x0045DB68, 0x0043DFDA,
		0x004A0282, 0x00828817, 0x0082BE05, 0x00827CC1, 0x00419171, 0, 0x00C0D264,
		0x0042B727, 0x00B6BBD7, 0x00B03B81, 0x004AC84B,
		0x00CB800C, 0x00CB7F9C, 0x00CB7FA0, 0x00CB7FA8, 0x00CB91C4,
		0x009E727C, 0x009E6840, 0x009E679B, 0x00A85446, 0x00AAB7CC,
		0x1700, 0xC, 0x00B541E5,
		0x00CB812C, 0x00CB80BC, 0x00CB80C0, 0x00CB80C8, 0x009F9CA1, 0x009F92CC, 0x009F9227, 0xA00, 0x00CB80B0,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const AutoSkillAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kAuto121 : kAuto113;
	}

	// The singletons, set in Hook()
	static void** gUserLocal = nullptr;
	static void** gContext = nullptr;
	static void** gSkillInfo = nullptr;
	static void** gSkillWindow = nullptr;
	static void** gMacro = nullptr;
	static void** gFuncKey = nullptr;
	static void** gModalDialog = nullptr;

	const size_t kMacroRunningOffset = 0xC;
	const size_t kAvatarOffset = 0x88; // In CUser, in both versions
	const int kExclRequestInterval = 300; // The client asks for the same before it sends a buff

	// CTemporaryStatView: ZList<ZRef<TEMPORARY_STAT>>. A position is the value of a node, the links are in front of it
	const size_t kIconHeadOffset = 0x10;
	const size_t kIconValueOffset = 0x4;
	const size_t kNodeSize = 0x10;
	const size_t kNodeNextOffset = 0x4;
	// TEMPORARY_STAT
	const size_t kIconFlagsOffset = 0xC;
	const size_t kIconTypeOffset = 0x1C;
	const size_t kIconIdOffset = 0x20;
	const int kSkillIcon = 2;

	// SKILLLEVELDATA, scrambled with its checksum behind it: see Addresses()

	// CUISkill
	const size_t kMessageHandlerOffset = 0x4; // IUIMsgHandler, `this` of the mouse functions
	const size_t kScrollPositionOffset = 0x38; // CCtrlScrollBar

	struct SKILLREF {
		DWORD dwUnused;
		DWORD* pEntry; // SKILLENTRY, starts with the id of the skill
	};

	// int __thiscall CUserLocal::DoActiveSkill(CUserLocal *this, int nSkillID, unsigned int nScanCode, int *pnConsumeCheck), ret C in both versions
	static int(__thiscall* CUserLocal__DoActiveSkill)(void* ecx, DWORD dwSkillId, DWORD dwScanCode, int* pnConsumeCheck) = nullptr;
	// TMS113 int __thiscall CUserLocal::IsImmovable(CUserLocal *this): dead, sitting, stunned or knocked back
	// TMS113 int __thiscall CUserLocal::IsFlying(CUserLocal *this). Any other skill ends the flight
	const DWORD kIsFlying = 0x0097E64D;
	// Conditions of the player, each one is a stat of the client // Dark sight, which ends with the next skill
	typedef int(__thiscall* CheckUser)(void* ecx);
	// TMS113 int __thiscall CAvatar::GetOneTimeAction(CAvatar *this), -1 without an attack or another action
	static int(__thiscall* CAvatar__GetOneTimeAction)(void* ecx) = nullptr;
	// TMS113 CField *__cdecl get_field(), nullptr in the cash shop and at the login
	static void* (__cdecl* get_field)() = nullptr;
	// TMS113 int __thiscall CWvsContext::CanSendExclRequest(CWvsContext *this, int tInterval, int bIgnoreDead)
	static int(__thiscall* CWvsContext__CanSendExclRequest)(void* ecx, int tInterval, int bIgnoreDead) = nullptr;
	// TMS113 int __thiscall CSkillInfo::GetSkillLevel(CSkillInfo *this, CharacterData *pCharacter, int nSkillID, SKILLENTRY **ppSkill)
	static int(__thiscall* CSkillInfo__GetSkillLevel)(void* ecx, void* pCharacter, DWORD dwSkillId, void** ppSkill) = nullptr;
	// TMS113 int __thiscall CSkillInfo::CheckConsumeForActiveSkill(CSkillInfo *this, CharacterData *, BasicStat *, SecondaryStat *, int nSkillID)
	// 1 if there is enough HP, MP, mesos and items
	// TMS113 ret 10h (4 stack params), TMS121 ret 18h (6 stack params, the last two are int* the client passes as 0)
	static int(__thiscall* CSkillInfo__CheckConsume)(void* ecx, void* pCharacter, void* pBasicStat, void* pSecondaryStat, DWORD dwSkillId) = nullptr;
	static int(__thiscall* CSkillInfo__CheckConsume121)(void* ecx, void* pCharacter, void* pBasicStat, void* pSecondaryStat, DWORD dwSkillId, int* pOut1, int* pOut2) = nullptr;
	// TMS113 SKILLLEVELDATA *__thiscall SKILLENTRY::GetLevelData(SKILLENTRY *this, int nSLV)
	static void* (__thiscall* SKILLENTRY__GetLevelData)(void* ecx, int nLevel) = nullptr;
	// TMS113 int __cdecl _ZtlSecureFuse<long>(const void *at, unsigned int uCS)
	static int(__cdecl* SecureRead)(const void* at, DWORD dwChecksum) = nullptr;
	// TMS113 int __thiscall ZMap<long, unsigned short, long>::GetAt(ZMap *this, const int *key, unsigned short *value)
	static int(__thiscall* GetCooldown)(void* ecx, const DWORD* pSkillId, void* pValue) = nullptr;
	static DWORD(__cdecl* ZMapHash)(DWORD dwKey, DWORD dwSeed) = nullptr;

	// TMS113 IWzCanvas **__thiscall CWnd::GetCanvas(CWnd *this, IWzCanvas **result), adds a reference
	static IWzCanvas** (__thiscall* CWnd__GetCanvas)(void* ecx, IWzCanvas** result) = nullptr;
	static void(__thiscall* CWnd__InvalidateRect)(void* ecx, const RECT* pRect) = nullptr;
	// TMS113 void __cdecl play_ui_sound(const wchar_t *sName), of Sound/UI.img
	static void(__cdecl* play_ui_sound)(const wchar_t* sName) = nullptr;


	// The places in the vtables of CUISkill and CUserLocal, with the functions that belong there: see Addresses()

	struct Icon {
		int nType;
		DWORD dwId;
		DWORD flags[4];
		int tLeft;
	};

	struct SkillState {
		DWORD flags[4]; // The stats of its icon, all 0 until it was seen once
		size_t nFails;
		DWORD tNext;
		bool bWaiting; // For tNext
	};

	enum ButtonImage {
		kNormal, // The skill is used automatically
		kDisabled, // It isn't. The button can still be clicked
		kPressed,
		kMouseOver,
		kDisabledMouseOver, // Optional
		kImageCount,
	};
	const wchar_t* const kImageNames[kImageCount] = { L"normal/0", L"disabled/0", L"pressed/0", L"mouseOver/0", L"disabledMouseOver/0" };

	// Switched by Hook.ini (AutoSkill), see AutoSkill::Enable
	static bool bEnabled = false;
	// Loaded on first use and kept for the whole session, so opening the window again never reads the wz files.
	// Never released, because the client's COM DLLs are unloaded before this one at exit
	static IWzCanvas* images[kImageCount] = {};
	static bool bImagesLoaded = false;

	// The skills that the character chose, also the ones it can't use at the moment
	static std::set<DWORD> chosen;
	static DWORD dwChosenOwner = 0;
	static std::map<DWORD, SkillState> states;
	static std::vector<Icon> icons;

	static DWORD dwDue = 0;
	static DWORD tLastUpdate = 0;
	static DWORD tNextCheck = 0;
	static DWORD tNextCast = 0;
	// The client calls a skill right now that the player didn't ask for
	static bool bCasting = false;

	// The skills whose button is below the cursor and was pressed
	static DWORD dwHovered = 0;
	static DWORD dwPressed = 0;

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	bool IsReached(DWORD tNow, DWORD tTime) {
		return (int)(tNow - tTime) >= 0;
	}

	bool IsSuitable(DWORD dwSkillId) {
		return std::binary_search(std::begin(kSkills), std::end(kSkills), dwSkillId);
	}

	int GetLevel(DWORD dwSkillId, void** ppEntry) {
		void* pCharacter = gContext == nullptr || *gContext == nullptr ? nullptr : Field<void*>(*gContext, Addresses().nCharacterDataOffset);
		return pCharacter == nullptr || gSkillInfo == nullptr || *gSkillInfo == nullptr ? 0 : CSkillInfo__GetSkillLevel(*gSkillInfo, pCharacter, dwSkillId, ppEntry);
	}

#pragma region Choice
	// Two servers can have a character with the same id
	std::string GetChoiceName() {
		return Config::ServerAddr + ":" + std::to_string(dwChosenOwner);
	}

	void LoadChoice() {
		const DWORD dwCharacterId = gUserLocal == nullptr || *gUserLocal == nullptr ? 0 : Field<DWORD>(*gUserLocal, Addresses().nCharacterIdOffset);
		if (dwCharacterId == 0 || dwCharacterId == dwChosenOwner) {
			return;
		}
		dwChosenOwner = dwCharacterId;
		dwDue = 0;
		states.clear();
		chosen.clear();
		for (DWORD dwSkillId : Preference::LoadList("AutoSkill", GetChoiceName().c_str())) {
			if (IsSuitable(dwSkillId)) {
				chosen.insert(dwSkillId);
			}
		}
	}

	void Toggle(DWORD dwSkillId) {
		if (chosen.erase(dwSkillId) == 0) {
			chosen.insert(dwSkillId);
		}
		states.erase(dwSkillId); // Try at once again
		dwDue = 0;
		if (!Preference::SaveList("AutoSkill", GetChoiceName().c_str(), std::vector<DWORD>(chosen.begin(), chosen.end()))) {
			DEBUG(L"Unable to save the automatic skills");
		}
	}
#pragma endregion

#pragma region Cast
	void ReadIcons() {
		icons.clear();
		BYTE* pPosition = Field<BYTE*>(*gContext, Addresses().nIconsOffset + kIconHeadOffset);
		while (pPosition != nullptr) {
			void* pIcon = Field<void*>(pPosition, kIconValueOffset);
			if (pIcon != nullptr) {
				Icon icon = { Field<int>(pIcon, kIconTypeOffset), Field<DWORD>(pIcon, kIconIdOffset), {}, Field<int>(pIcon, Addresses().nIconTimeOffset) };
				memcpy(icon.flags, (BYTE*)pIcon + kIconFlagsOffset, sizeof(icon.flags));
				icons.push_back(icon);
			}
			BYTE* pNext = Field<BYTE*>(pPosition - kNodeSize, kNodeNextOffset);
			pPosition = pNext == nullptr ? nullptr : pNext + kNodeSize;
		}
	}

	// Another skill or an item has replaced it. Using it again would replace the other one, and two players
	// who both do that would never stop
	bool IsReplaced(const SkillState& state) {
		DWORD missing[4];
		memcpy(missing, state.flags, sizeof(missing));
		for (const Icon& icon : icons) {
			for (int i = 0; i < 4; i++) {
				missing[i] &= ~icon.flags[i];
			}
		}
		const DWORD dwFlags = state.flags[0] | state.flags[1] | state.flags[2] | state.flags[3];
		return dwFlags != 0 && (missing[0] | missing[1] | missing[2] | missing[3]) == 0;
	}

	bool HasCooltime(void* pEntry, int nLevel) {
		void* pData = SKILLENTRY__GetLevelData(pEntry, nLevel);
		return pData != nullptr && SecureRead((BYTE*)pData + Addresses().nCooltimeOffset, Field<DWORD>(pData, Addresses().nCooltimeChecksumOffset)) > 0;
	}

	// On TMS121 the cooldown map has no GetAt of its own (it is inlined at the call sites), so look it up here:
	// buckets at +4, bucket count at +8, nodes link at +4 with the key at +8 (the ZMap layout of both versions)
	bool HasCooldown(DWORD dwSkillId) {
		const AutoSkillAddresses& a = Addresses();
		void* pMap = (BYTE*)*gContext + a.nCooldownsOffset;
		if (ClientVersion::Get() != ClientVersion::Id::V121) {
			return GetCooldown(pMap, &dwSkillId, nullptr) != 0;
		}
		BYTE* pBuckets = Field<BYTE*>(pMap, 4);
		const DWORD dwCount = Field<DWORD>(pMap, 8);
		if (pBuckets == nullptr || dwCount == 0) {
			return false;
		}
		BYTE* pNode = Field<BYTE*>(pBuckets, (ZMapHash(dwSkillId, 5) % dwCount) * sizeof(void*));
		while (pNode != nullptr) {
			if (Field<DWORD>(pNode, 8) == dwSkillId) {
				return true;
			}
			pNode = Field<BYTE*>(pNode, 4);
		}
		return false;
	}

	bool IsDue(DWORD dwSkillId, DWORD tNow) {
		void* pEntry = nullptr;
		const int nLevel = GetLevel(dwSkillId, &pEntry);
		if (nLevel <= 0 || pEntry == nullptr) {
			return false;
		}
		SkillState& state = states[dwSkillId];
		const auto icon = std::find_if(icons.begin(), icons.end(), [dwSkillId](const Icon& icon) {
			return icon.nType == kSkillIcon && icon.dwId == dwSkillId;
		});
		if (icon != icons.end()) {
			for (int i = 0; i < 4; i++) {
				state.flags[i] |= icon->flags[i];
			}
			// A skill with a cooldown would only be refused, so it waits until the icon is gone
			if (icon->tLeft > kEarly || HasCooltime(pEntry, nLevel)) {
				state.nFails = 0;
				state.bWaiting = false;
				return false;
			}
		}
		else if (IsReplaced(state)) {
			state.nFails = 0;
			state.bWaiting = false;
			return false;
		}
		if (state.bWaiting && !IsReached(tNow, state.tNext)) {
			return false;
		}
		if (HasCooldown(dwSkillId)) {
			return false;
		}
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			return CSkillInfo__CheckConsume121(*gSkillInfo, Field<void*>(*gContext, Addresses().nCharacterDataOffset), (BYTE*)*gContext + Addresses().nBasicStatOffset,
				(BYTE*)*gContext + Addresses().nSecondaryStatOffset, dwSkillId, nullptr, nullptr) == 1;
		}
		return CSkillInfo__CheckConsume(*gSkillInfo, Field<void*>(*gContext, Addresses().nCharacterDataOffset), (BYTE*)*gContext + Addresses().nBasicStatOffset,
			(BYTE*)*gContext + Addresses().nSecondaryStatOffset, dwSkillId) == 1;
	}

	DWORD FindDue(DWORD tNow) {
		ReadIcons();
		for (DWORD dwSkillId : chosen) {
			if (IsDue(dwSkillId, tNow)) {
				return dwSkillId;
			}
		}
		return 0;
	}

	bool IsInTown() {
		void* pField = get_field();
		return pField == nullptr || Field<int>(pField, Addresses().nTownOffset) != 0;
	}

	// On TMS121 there is no IsFlying thunk: the player flies when its CVecCtrlUser does (vtable slot 2, as in
	// DoubleJump). On TMS113 the thunk at 0x0097E64D asks the object at CWvsContext+0x2CA4 instead.
	bool IsFlying(void* pUser) {
		const AutoSkillAddresses& a = Addresses();
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			BYTE* pInterface = Field<BYTE*>(pUser, a.nVecCtrlOffset);
			if (pInterface == nullptr) {
				return false;
			}
			void* pVecCtrl = pInterface - a.nVecCtrlInterfaceOffset;
			typedef int(__thiscall* CheckVecCtrl)(void* ecx);
			return Field<CheckVecCtrl*>(pVecCtrl, 0)[2](pVecCtrl) != 0;
		}
		typedef int(__thiscall* CheckUser2)(void* ecx);
		return reinterpret_cast<CheckUser2>(0x0097E64D)(pUser) != 0;
	}

	// Everything that a key would be refused for, and what a skill would end
	bool IsFree(void* pUser) {
		const AutoSkillAddresses& a = Addresses();
		if (Field<int>(pUser, a.nMorphOffset) != 0 || Field<int>(pUser, a.nRidingOffset) != 0 ||
			Field<int>(pUser, a.nPreparedSkillOffset) != 0 || IsFlying(pUser) ||
			(gModalDialog != nullptr && *gModalDialog != nullptr) ||
			(gMacro != nullptr && *gMacro != nullptr && Field<int>(*gMacro, kMacroRunningOffset) != 0) ||
			(gFuncKey != nullptr && *gFuncKey != nullptr && Field<int>(*gFuncKey, a.nFuncKeyBusyOffset) != 0)) {
			return false;
		}
		const DWORD dwChecks[] = { a.dwIsImmovable, a.dwIsHidden, a.dwIsWindWalk, a.dwIsSealed, a.dwIsAttracted };
		for (DWORD dwCheck : dwChecks) {
			if (reinterpret_cast<CheckUser>(dwCheck)(pUser)) {
				return false;
			}
		}
		return CAvatar__GetOneTimeAction((BYTE*)pUser + kAvatarOffset) < 0 && CWvsContext__CanSendExclRequest(*gContext, kExclRequestInterval, 0);
	}

	void Cast(void* pUser, DWORD dwSkillId, DWORD tNow) {
		struct Scope {
			Scope() { bCasting = true; }
			~Scope() { bCasting = false; }
		};
		SkillState& state = states[dwSkillId];
		state.tNext = tNow + kRetryDelays[(std::min)(state.nFails, _countof(kRetryDelays) - 1)];
		state.nFails++; // Until its icon appears
		state.bWaiting = true;
		tNextCast = tNow + kCastInterval;
		Scope scope;
		// The same as pressing the key of the skill, so every other check stays the client's
		const int nResult = CUserLocal__DoActiveSkill(pUser, dwSkillId, 0, nullptr);
		(void)nResult;
		DEBUG(L"AutoSkill cast id=" + std::to_wstring(dwSkillId) + L" ret=" + std::to_wstring(nResult));
	}

	void LoadImages();

	void Update(void* pUser) {
		const DWORD tNow = GetTickCount();
		if (tNow - tLastUpdate > kPauseLength) {
			tNextCast = tNow + kEnterDelay;
			tNextCheck = tNow;
			dwDue = 0;
		}
		tLastUpdate = tNow;
		if (!bEnabled || gContext == nullptr || *gContext == nullptr || gSkillInfo == nullptr || *gSkillInfo == nullptr || pUser != *gUserLocal) {
			return;
		}
		LoadChoice();
		if (chosen.empty() || !IsReached(tNow, tNextCast)) {
			return;
		}
		if (IsReached(tNow, tNextCheck)) {
			tNextCheck = tNow + kCheckInterval;
			LoadImages();
			// Without the images there is no button that could stop it
			dwDue = images[kNormal] == nullptr || IsInTown() ? 0 : FindDue(tNow);
		}
#if IS_DEBUG_MODE
		static DWORD tLastDiag = 0;
		if (tNow - tLastDiag >= 2000) {
			tLastDiag = tNow;
			const DWORD dwFirst = *chosen.begin();
			int nConsume = -1;
			if (ClientVersion::Get() == ClientVersion::Id::V121) {
				nConsume = CSkillInfo__CheckConsume121(*gSkillInfo, Field<void*>(*gContext, Addresses().nCharacterDataOffset), (BYTE*)*gContext + Addresses().nBasicStatOffset,
					(BYTE*)*gContext + Addresses().nSecondaryStatOffset, dwFirst, nullptr, nullptr);
			}
			else {
				nConsume = CSkillInfo__CheckConsume(*gSkillInfo, Field<void*>(*gContext, Addresses().nCharacterDataOffset), (BYTE*)*gContext + Addresses().nBasicStatOffset,
					(BYTE*)*gContext + Addresses().nSecondaryStatOffset, dwFirst);
			}
			void* pEntry = nullptr;
			const int nLevel = GetLevel(dwFirst, &pEntry);
			const bool bIcon = std::any_of(icons.begin(), icons.end(), [dwFirst](const Icon& icon) { return icon.nType == kSkillIcon && icon.dwId == dwFirst; });
			DEBUG(L"AutoSkill update due=" + std::to_wstring(dwDue) + L" town=" + std::to_wstring(IsInTown() ? 1 : 0) +
				L" free=" + std::to_wstring(IsFree(pUser) ? 1 : 0) + L" skill=" + std::to_wstring(dwFirst) +
				L" level=" + std::to_wstring(nLevel) + L" icon=" + std::to_wstring(bIcon ? 1 : 0) +
				L" cool=" + std::to_wstring(pEntry != nullptr && HasCooltime(pEntry, nLevel) ? 1 : 0) + L" cd=" + std::to_wstring(HasCooldown(dwFirst) ? 1 : 0) +
				L" consume=" + std::to_wstring(nConsume));
		}
#endif
		// Asked in every update: between two attacks with a held key there is only one
		if (dwDue != 0 && IsFree(pUser)) {
			const DWORD dwSkillId = dwDue;
			dwDue = 0;
			Cast(pUser, dwSkillId, tNow);
		}
	}

	// TMS113 void __thiscall CUserLocal::Update(CUserLocal *this). It handles the keys at its start and the actions later,
	// so a skill comes before the next attack of a held key
	static void(__thiscall* CUserLocal__Update)(void* ecx) = nullptr;
	void __fastcall CUserLocal__Update_Hook(void* ecx, void* edx) {
		Update(ecx);
		CUserLocal__Update(ecx);
	}

	// TMS113 void __cdecl CHATLOG_ADD(const ZXString<char> *sText, int nType). The player didn't press anything, so the reason
	// why a skill can't be used would only fill the chat
	static void(__cdecl* _CHATLOG_ADD)(const void* sText, int nType) = nullptr;
	void __cdecl CHATLOG_ADD_Hook(const void* sText, int nType) {
		if (!bCasting) {
			_CHATLOG_ADD(sText, nType);
		}
	}
#pragma endregion

#pragma region Button
	void LoadImages() {
		if (bImagesLoaded) {
			return;
		}
		bImagesLoaded = true;
		for (const wchar_t* sPath : kButtonPaths) {
			for (int i = 0; i < kImageCount; i++) {
				if (images[i] == nullptr) {
					images[i] = ResMan::GetCanvas(std::wstring(sPath) + kImageNames[i]).Detach();
				}
			}
			if (images[kNormal] != nullptr && images[kDisabled] != nullptr) {
				break;
			}
		}
		if (images[kNormal] == nullptr || images[kDisabled] == nullptr) {
			DEBUG(L"Unable to load the BtAuto button pictures, no automatic skills");
			images[kNormal] = nullptr;
			return;
		}
		// The pictures of TMS121 are larger; the clickable area follows the picture that is actually drawn
		UINT nWidth = 0;
		UINT nHeight = 0;
		if (SUCCEEDED(images[kNormal]->get_width(&nWidth)) && SUCCEEDED(images[kNormal]->get_height(&nHeight)) &&
			nWidth > 0 && nHeight > 0 && nWidth <= 200 && nHeight <= 100) {
			nButtonWidth = (int)nWidth;
			nButtonHeight = (int)nHeight;
		}
		if (images[kMouseOver] == nullptr) {
			images[kMouseOver] = images[kNormal];
		}
		if (images[kPressed] == nullptr) {
			images[kPressed] = images[kNormal];
		}
		if (images[kDisabledMouseOver] == nullptr) {
			images[kDisabledMouseOver] = images[kMouseOver];
		}
	}

	bool HasButtons() {
		if (!bEnabled) {
			return false;
		}
		LoadImages();
		if (images[kNormal] == nullptr) {
			return false;
		}
		LoadChoice();
		return dwChosenOwner != 0;
	}

	bool IsSkillEx(void* pWindow) {
		return Addresses().dwVTableSkillEx != 0 && *reinterpret_cast<DWORD*>(pWindow) == Addresses().dwVTableSkillEx;
	}

	// The skill of a visible cell (a row of CUISkill, a grid cell of CUISkillEx), or 0
	DWORD GetSkillIdOfCell(void* pWindow, int nCell) {
		void* pScrollBar = Field<void*>(pWindow, Addresses().nScrollBarOffset);
		// CUISkillEx holds the visible root (and with it the skills) one field later than CUISkill,
		// and its scrollbar counts pairs of skills
		const bool bEx = IsSkillEx(pWindow);
		const size_t nSkillsOffset = bEx ? Addresses().nSkillsOffsetEx : Addresses().nSkillsOffset;
		const SKILLREF* pSkills = Field<const SKILLREF*>(pWindow, nSkillsOffset);
		if (pScrollBar == nullptr || pSkills == nullptr) {
			return 0;
		}
		// The number of elements is in front of the first one
		const DWORD dwIndex = Field<DWORD>(pScrollBar, kScrollPositionOffset) * (bEx ? 2 : 1) + nCell;
		if (dwIndex >= ((const DWORD*)pSkills)[-1] || pSkills[dwIndex].pEntry == nullptr) {
			return 0;
		}
		return *pSkills[dwIndex].pEntry;
	}

	// The skill of a visible cell, or 0 if it has no button
	DWORD GetSkillOfRow(void* pWindow, int nCell) {
		const DWORD dwSkillId = GetSkillIdOfCell(pWindow, nCell);
		return dwSkillId != 0 && IsSuitable(dwSkillId) && GetLevel(dwSkillId, nullptr) > 0 ? dwSkillId : 0;
	}

	DWORD GetSkillAt(void* pWindow, int x, int y) {
		if (IsSkillEx(pWindow)) {
			const int nCol = x >= kButtonXEx && x < kButtonXEx + nButtonWidth ? 0
				: x >= kButtonXEx + kSkillColWidthEx && x < kButtonXEx + kSkillColWidthEx + nButtonWidth ? 1 : -1;
			const int nRow = y >= kButtonYEx && y < kButtonYEx + nButtonHeight ? 0
				: y >= kButtonYEx + kRowHeight && y < kButtonYEx + kRowHeight + nButtonHeight ? 1 : -1;
			return nCol >= 0 && nRow >= 0 && HasButtons() ? GetSkillOfRow(pWindow, 2 * nRow + nCol) : 0;
		}
		if (x < kButtonX || x >= kButtonX + nButtonWidth || y < kButtonY || (y - kButtonY) % kRowHeight >= nButtonHeight) {
			return 0;
		}
		const int nRow = (y - kButtonY) / kRowHeight;
		return nRow < kRowCount && HasButtons() ? GetSkillOfRow(pWindow, nRow) : 0;
	}

	void SetMouse(void* pWindow, DWORD dwNewHovered, DWORD dwNewPressed) {
		if (dwHovered == dwNewHovered && dwPressed == dwNewPressed) {
			return;
		}
		dwHovered = dwNewHovered;
		dwPressed = dwNewPressed;
		CWnd__InvalidateRect(pWindow, nullptr);
	}

	IWzCanvas* GetImage(DWORD dwSkillId) {
		const bool bOn = chosen.count(dwSkillId) != 0;
		if (dwSkillId == dwHovered) {
			return images[dwSkillId == dwPressed ? kPressed : bOn ? kMouseOver : kDisabledMouseOver];
		}
		return images[bOn ? kNormal : kDisabled];
	}

	void DrawButtons(void* ecx) {
#if IS_DEBUG_MODE
		static int nDiagDraws = 0;
		if (nDiagDraws < 2) {
			nDiagDraws++;
			LoadChoice();
			void* pScrollBar = Field<void*>(ecx, Addresses().nScrollBarOffset);
			const DWORD dwScroll = pScrollBar == nullptr ? 0 : Field<DWORD>(pScrollBar, kScrollPositionOffset);
			DEBUG(L"AutoSkill draw ex=" + std::to_wstring(IsSkillEx(ecx) ? 1 : 0) + L" enabled=" + std::to_wstring(bEnabled ? 1 : 0) +
				L" owner=" + std::to_wstring(dwChosenOwner) + L" scroll=" + std::to_wstring(dwScroll));
			for (int i = 0; i < kRowCount; i++) {
				const DWORD dwRaw = GetSkillIdOfCell(ecx, i);
				DEBUG(L"AutoSkill cell " + std::to_wstring(i) + L" id=" + std::to_wstring(dwRaw) +
					L" suitable=" + std::to_wstring(IsSuitable(dwRaw) ? 1 : 0) + L" level=" + std::to_wstring(GetLevel(dwRaw, nullptr)));
			}
		}
#endif
		if (!HasButtons()) {
			return;
		}
		IWzCanvas* pCanvas = nullptr;
		CWnd__GetCanvas(ecx, &pCanvas);
		if (pCanvas == nullptr) {
			return;
		}
		const bool bEx = IsSkillEx(ecx);
		for (int i = 0; i < kRowCount; i++) {
			const DWORD dwSkillId = GetSkillOfRow(ecx, i);
			if (dwSkillId != 0) {
				const int x = bEx ? kButtonXEx + (i % 2) * kSkillColWidthEx : kButtonX;
				const int y = bEx ? kButtonYEx + (i / 2) * kRowHeight : kButtonY + i * kRowHeight;
				pCanvas->raw_Copy(x, y, GetImage(dwSkillId), _variant_t(255L));
			}
		}
		pCanvas->Release();
	}

	// void __thiscall CUISkill::Draw(CUISkill *this, const RECT *pRect), and the CUISkillEx one of TMS121,
	// which does not call the base Draw
	static void(__thiscall* CUISkill__Draw)(void* ecx, const RECT* pRect) = nullptr;
	static void(__thiscall* CUISkillEx__Draw)(void* ecx, const RECT* pRect) = nullptr;
	void __fastcall CUISkill__Draw_Hook(void* ecx, void* edx, const RECT* pRect) {
		CUISkill__Draw(ecx, pRect);
		DrawButtons(ecx);
	}
	void __fastcall CUISkillEx__Draw_Hook(void* ecx, void* edx, const RECT* pRect) {
		CUISkillEx__Draw(ecx, pRect);
		DrawButtons(ecx);
	}

	// int __thiscall CUISkill::OnMouseMove(IUIMsgHandler *this, int rx, int ry), and the CUISkillEx one of TMS121
	typedef int(__thiscall* MouseMove_t)(void* ecx, int rx, int ry);
	static MouseMove_t CUISkill__OnMouseMove = nullptr;
	static MouseMove_t CUISkillEx__OnMouseMove = nullptr;
	int MouseMoveCommon(void* ecx, int rx, int ry, MouseMove_t pOriginal) {
		void* pWindow = (BYTE*)ecx - kMessageHandlerOffset;
		const DWORD dwSkillId = GetSkillAt(pWindow, rx, ry);
		SetMouse(pWindow, dwSkillId, dwPressed);
		// The description of the skill would cover the button, so the client is told that the cursor is outside of the rows
		return dwSkillId != 0 ? pOriginal(ecx, -1, -1) : pOriginal(ecx, rx, ry);
	}
	int __fastcall CUISkill__OnMouseMove_Hook(void* ecx, void* edx, int rx, int ry) {
		return MouseMoveCommon(ecx, rx, ry, CUISkill__OnMouseMove);
	}
	int __fastcall CUISkillEx__OnMouseMove_Hook(void* ecx, void* edx, int rx, int ry) {
		return MouseMoveCommon(ecx, rx, ry, CUISkillEx__OnMouseMove);
	}

	// int __thiscall CUISkill::OnMouseButton(IUIMsgHandler *this, unsigned int msg, unsigned int wParam, int rx, int ry), and the CUISkillEx one
	typedef int(__thiscall* MouseButton_t)(void* ecx, UINT msg, WPARAM wParam, int rx, int ry);
	static MouseButton_t CUISkill__OnMouseButton = nullptr;
	static MouseButton_t CUISkillEx__OnMouseButton = nullptr;
	int MouseButtonCommon(void* ecx, UINT msg, WPARAM wParam, int rx, int ry, MouseButton_t pOriginal) {
		void* pWindow = (BYTE*)ecx - kMessageHandlerOffset;
		const DWORD dwSkillId = GetSkillAt(pWindow, rx, ry);
		// The second click of two fast ones is a double click, which would use the skill
		if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
			SetMouse(pWindow, dwSkillId, dwSkillId);
			if (dwSkillId != 0) {
				return 1;
			}
		}
		else if (msg == WM_LBUTTONUP && dwPressed != 0) {
			if (dwPressed == dwSkillId) {
				Toggle(dwSkillId);
				play_ui_sound(L"BtMouseClick");
			}
			SetMouse(pWindow, dwSkillId, 0);
			return 1;
		}
		return pOriginal(ecx, msg, wParam, rx, ry);
	}
	int __fastcall CUISkill__OnMouseButton_Hook(void* ecx, void* edx, UINT msg, WPARAM wParam, int rx, int ry) {
		return MouseButtonCommon(ecx, msg, wParam, rx, ry, CUISkill__OnMouseButton);
	}
	int __fastcall CUISkillEx__OnMouseButton_Hook(void* ecx, void* edx, UINT msg, WPARAM wParam, int rx, int ry) {
		return MouseButtonCommon(ecx, msg, wParam, rx, ry, CUISkillEx__OnMouseButton);
	}

	// void __thiscall CUIWnd::OnMouseEnter(IUIMsgHandler *this, int bEnter), shared by both windows
	static void(__thiscall* CUIWnd__OnMouseEnter)(void* ecx, int bEnter) = nullptr;
	void __fastcall CUISkill__OnMouseEnter_Hook(void* ecx, void* edx, int bEnter) {
		CUIWnd__OnMouseEnter(ecx, bEnter);
		if (!bEnter) {
			SetMouse((BYTE*)ecx - kMessageHandlerOffset, 0, 0);
		}
	}
#pragma endregion

	struct Slot {
		DWORD dwSlot;
		DWORD dwFunction;
		void* pHook;
	};
	const Slot* Slots(DWORD& dwSlots) {
		const AutoSkillAddresses& a = Addresses();
		static const Slot kSlots113[] = {
			{ a.dwDrawSlot, a.dwDraw, CUISkill__Draw_Hook },
			{ a.dwMouseButtonSlot, a.dwMouseButton, CUISkill__OnMouseButton_Hook },
			{ a.dwMouseMoveSlot, a.dwMouseMove, CUISkill__OnMouseMove_Hook },
			{ a.dwMouseEnterSlot, a.dwMouseEnter, CUISkill__OnMouseEnter_Hook },
			{ a.dwUpdateSlot, a.dwUpdate, CUserLocal__Update_Hook },
		};
		static const Slot kSlots121[] = {
			{ a.dwDrawSlot, a.dwDraw, CUISkill__Draw_Hook },
			{ a.dwMouseButtonSlot, a.dwMouseButton, CUISkill__OnMouseButton_Hook },
			{ a.dwMouseMoveSlot, a.dwMouseMove, CUISkill__OnMouseMove_Hook },
			{ a.dwMouseEnterSlot, a.dwMouseEnter, CUISkill__OnMouseEnter_Hook },
			{ a.dwUpdateSlot, a.dwUpdate, CUserLocal__Update_Hook },
			{ a.dwDrawExSlot, a.dwDrawEx, CUISkillEx__Draw_Hook },
			{ a.dwMouseButtonExSlot, a.dwMouseButtonEx, CUISkillEx__OnMouseButton_Hook },
			{ a.dwMouseMoveExSlot, a.dwMouseMoveEx, CUISkillEx__OnMouseMove_Hook },
			{ a.dwMouseEnterExSlot, a.dwMouseEnter, CUISkill__OnMouseEnter_Hook },
		};
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		dwSlots = (DWORD)(bIs121 ? _countof(kSlots121) : _countof(kSlots113));
		return bIs121 ? kSlots121 : kSlots113;
	}

	bool WriteSlot(DWORD dwSlot, void* pFunction) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwSlot, sizeof(DWORD), PAGE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)dwSlot = (DWORD)pFunction;
		VirtualProtect((void*)dwSlot, sizeof(DWORD), dwProtect, &dwProtect);
		return true;
	}

	// Nothing is changed unless every function is where it should be
	bool CheckClient() {
		const AutoSkillAddresses& a = Addresses();
		struct FunctionCheck {
			DWORD dwAddress;
			BYTE code[8];
		};
		const FunctionCheck functions113[] = {
			{ a.dwDoActiveSkill, { 0xB8, 0xC4, 0x47, 0xB0, 0x00, 0xE8, 0x63, 0x44 } },
			{ a.dwIsImmovable, { 0x56, 0x8B, 0xF1, 0x8B, 0x86, 0xA4, 0x27, 0x00 } },
			{ 0x0097E64D, { 0xA1, 0x80, 0xD2, 0xBE, 0x00, 0x8B, 0x88, 0xA4 } },
			{ a.dwIsHidden, { 0x8B, 0x01, 0xFF, 0x50, 0x08, 0xFF, 0xB0, 0xDC } },
			{ a.dwIsWindWalk, { 0x8B, 0x01, 0xFF, 0x50, 0x08, 0xFF, 0xB0, 0xFC } },
			{ a.dwIsSealed, { 0x8B, 0x01, 0xFF, 0x50, 0x08, 0xFF, 0xB0, 0x2C } },
			{ a.dwIsAttracted, { 0x8B, 0x01, 0xFF, 0x50, 0x08, 0xFF, 0xB0, 0x38 } },
			{ a.dwGetOneTimeAction, { 0x56, 0x8B, 0xF1, 0xE8, 0x68, 0x01, 0x00, 0x00 } },
			{ a.dwGetField, { 0x56, 0x8B, 0x35, 0xEC, 0x34, 0xBF, 0x00, 0x85 } },
			{ a.dwCanSendExclRequest, { 0x56, 0x8B, 0xF1, 0x83, 0xBE, 0x78, 0x20, 0x00 } },
			{ a.dwGetSkillLevel, { 0x55, 0x8B, 0xEC, 0x51, 0x8B, 0x55, 0x0C, 0xB8 } },
			{ a.dwCheckConsume, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24, 0x53, 0x8B } },
			{ a.dwGetLevelData, { 0xB8, 0xE4, 0xB1, 0xAD, 0x00, 0xE8, 0x78, 0xFC } },
			{ a.dwSecureRead, { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x53, 0x8B } },
			{ a.dwGetCooldown, { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x04, 0x00, 0x57 } },
			{ a.dwGetCanvas, { 0xB8, 0xA3, 0x24, 0xAA, 0x00, 0xE8, 0xEA, 0x2D } },
			{ a.dwInvalidateRect, { 0x33, 0xC0, 0x39, 0x44, 0x24, 0x04, 0x56, 0x8B } },
			{ a.dwPlaySound, { 0xB8, 0xBC, 0x5F, 0xB0, 0x00, 0xE8, 0x9D, 0x10 } },
			{ a.dwChatLog, { 0xB8, 0xE0, 0xA7, 0xAA, 0x00, 0xE8, 0xE9, 0x73 } },
		};
		const FunctionCheck functions121[] = {
			{ a.dwDoActiveSkill, { 0xB8, 0x9C, 0x76, 0xC9, 0x00, 0xE8, 0xB8, 0x3A } },
			{ a.dwIsImmovable, { 0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x80, 0x36, 0x00 } },
			{ a.dwIsHidden, { 0x8B, 0x01, 0xFF, 0x50, 0x08, 0xFF, 0xB0, 0xDC } },
			{ a.dwIsWindWalk, { 0x8B, 0x01, 0xFF, 0x50, 0x08, 0xFF, 0xB0, 0x34 } },
			{ a.dwIsSealed, { 0x8B, 0x01, 0xFF, 0x50, 0x08, 0xFF, 0xB0, 0x5C } },
			{ a.dwIsAttracted, { 0x8B, 0x01, 0xFF, 0x50, 0x08, 0xFF, 0xB0, 0x8C } },
			{ a.dwGetOneTimeAction, { 0x56, 0x8B, 0xF1, 0xE8, 0xB4, 0x01, 0x00, 0x00 } },
			{ a.dwGetField, { 0x56, 0x8B, 0x35, 0xF4, 0x6E, 0xDA, 0x00, 0x85 } },
			{ a.dwCanSendExclRequest, { 0x56, 0x8B, 0xF1, 0x83, 0xBE, 0x88, 0x20, 0x00 } },
			{ a.dwGetSkillLevel, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x8B, 0x45, 0x0C } },
			{ a.dwCheckConsume, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24, 0x53, 0x56 } },
			{ a.dwGetLevelData, { 0xB8, 0x48, 0x78, 0xC6, 0x00, 0xE8, 0x31, 0x51 } },
			{ a.dwSecureRead, { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x53, 0x8B } },
			{ a.dwHash, { 0xFF, 0x74, 0x24, 0x08, 0xFF, 0x74, 0x24, 0x08 } },
			{ a.dwGetCanvas, { 0xB8, 0x2F, 0x5F, 0xC2, 0x00, 0xE8, 0xCB, 0x16 } },
			{ a.dwInvalidateRect, { 0x33, 0xC0, 0x39, 0x44, 0x24, 0x04, 0x56, 0x8B } },
			{ a.dwPlaySound, { 0xB8, 0x8C, 0x91, 0xC9, 0x00, 0xE8, 0x71, 0x92 } },
			{ a.dwChatLog, { 0xB8, 0x30, 0xFB, 0xC2, 0x00, 0xE8, 0xA7, 0x05 } },
			{ a.dwIsUserFlying, { 0x56, 0x8B, 0xF1, 0xE8, 0xBF, 0xB2, 0xF3, 0xFF } },
			{ a.dwDrawEx, { 0xB8, 0x2A, 0x55, 0xC8, 0x00, 0xE8, 0x51, 0x31 } },
			{ a.dwMouseButtonEx, { 0xB8, 0xDA, 0x53, 0xC8, 0x00, 0xE8, 0x26, 0x3B } },
			{ a.dwMouseMoveEx, { 0x53, 0x56, 0x57, 0x6A, 0x00, 0xFF, 0x74, 0x24 } },
		};
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		const FunctionCheck* functions = bIs121 ? functions121 : functions113;
		const size_t nFunctions = bIs121 ? _countof(functions121) : _countof(functions113);
		for (size_t i = 0; i < nFunctions; i++) {
			if (memcmp((const void*)functions[i].dwAddress, functions[i].code, sizeof(functions[i].code)) != 0) {
				return false;
			}
		}
		DWORD dwSlots = 0;
		const Slot* slots = Slots(dwSlots);
		for (DWORD i = 0; i < dwSlots; i++) {
			if (*(const DWORD*)slots[i].dwSlot != slots[i].dwFunction) {
				return false;
			}
		}
		return true;
	}
}

namespace AutoSkill {
	bool Hook() {
		const AutoSkillAddresses& a = Addresses();
		gUserLocal = reinterpret_cast<void**>(a.dwUserLocal);
		gContext = reinterpret_cast<void**>(a.dwContext);
		gSkillInfo = reinterpret_cast<void**>(a.dwSkillInfo);
		gSkillWindow = reinterpret_cast<void**>(a.dwSkillWindow);
		gMacro = reinterpret_cast<void**>(a.dwMacro);
		gFuncKey = reinterpret_cast<void**>(a.dwFuncKey);
		if (a.dwModalDialog != 0) {
			gModalDialog = reinterpret_cast<void**>(a.dwModalDialog);
		}
		CUserLocal__DoActiveSkill = reinterpret_cast<decltype(CUserLocal__DoActiveSkill)>(a.dwDoActiveSkill);
		CAvatar__GetOneTimeAction = reinterpret_cast<decltype(CAvatar__GetOneTimeAction)>(a.dwGetOneTimeAction);
		get_field = reinterpret_cast<decltype(get_field)>(a.dwGetField);
		CWvsContext__CanSendExclRequest = reinterpret_cast<decltype(CWvsContext__CanSendExclRequest)>(a.dwCanSendExclRequest);
		CSkillInfo__GetSkillLevel = reinterpret_cast<decltype(CSkillInfo__GetSkillLevel)>(a.dwGetSkillLevel);
		CSkillInfo__CheckConsume = reinterpret_cast<decltype(CSkillInfo__CheckConsume)>(a.dwCheckConsume);
		CSkillInfo__CheckConsume121 = reinterpret_cast<decltype(CSkillInfo__CheckConsume121)>(a.dwCheckConsume);
		SKILLENTRY__GetLevelData = reinterpret_cast<decltype(SKILLENTRY__GetLevelData)>(a.dwGetLevelData);
		SecureRead = reinterpret_cast<decltype(SecureRead)>(a.dwSecureRead);
		if (a.dwGetCooldown != 0) {
			GetCooldown = reinterpret_cast<decltype(GetCooldown)>(a.dwGetCooldown);
		}
		if (a.dwHash != 0) {
			ZMapHash = reinterpret_cast<decltype(ZMapHash)>(a.dwHash);
		}
		CWnd__GetCanvas = reinterpret_cast<decltype(CWnd__GetCanvas)>(a.dwGetCanvas);
		CWnd__InvalidateRect = reinterpret_cast<decltype(CWnd__InvalidateRect)>(a.dwInvalidateRect);
		play_ui_sound = reinterpret_cast<decltype(play_ui_sound)>(a.dwPlaySound);
		CUserLocal__Update = reinterpret_cast<decltype(CUserLocal__Update)>(a.dwUpdate);
		CUISkill__Draw = reinterpret_cast<decltype(CUISkill__Draw)>(a.dwDraw);
		CUISkill__OnMouseMove = reinterpret_cast<decltype(CUISkill__OnMouseMove)>(a.dwMouseMove);
		CUISkill__OnMouseButton = reinterpret_cast<decltype(CUISkill__OnMouseButton)>(a.dwMouseButton);
		CUIWnd__OnMouseEnter = reinterpret_cast<decltype(CUIWnd__OnMouseEnter)>(a.dwMouseEnter);
		if (a.dwDrawEx != 0) {
			CUISkillEx__Draw = reinterpret_cast<decltype(CUISkillEx__Draw)>(a.dwDrawEx);
			CUISkillEx__OnMouseButton = reinterpret_cast<decltype(CUISkillEx__OnMouseButton)>(a.dwMouseButtonEx);
			CUISkillEx__OnMouseMove = reinterpret_cast<decltype(CUISkillEx__OnMouseMove)>(a.dwMouseMoveEx);
		}
		if (!CheckClient()) {
			DEBUG(L"Unable to match the skill window and the player of the client");
			return false;
		}
		SADDR(&_CHATLOG_ADD, a.dwChatLog);
		bool ok = SHOOK(true, &_CHATLOG_ADD, CHATLOG_ADD_Hook);
		DWORD dwSlots = 0;
		const Slot* slots = Slots(dwSlots);
		for (DWORD i = 0; i < dwSlots; i++) {
			ok = ok && WriteSlot(slots[i].dwSlot, slots[i].pHook);
		}
		return ok;
	}

	void Enable(bool bEnable) {
		if (bEnabled == bEnable) {
			return;
		}
		bEnabled = bEnable;
		dwDue = 0;
		dwHovered = 0;
		dwPressed = 0;
		if (gSkillWindow != nullptr && *gSkillWindow != nullptr) {
			CWnd__InvalidateRect(*gSkillWindow, nullptr);
		}
	}
}
