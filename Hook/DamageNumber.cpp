#include "pch.h"
#include "DamageCap.h"
#include "DamageNumber.h"
#include "DamageSkin.h"
#include "Preference.h"
#include "Resources/ClientVersion.h"

#include <map>

namespace {
	// Saved in the launcher's own registry key, see Preference. The old names are where the client kept them
	const char* const kPreferenceNames[DamageNumber::kOwnerCount] = { "DamageNumber", "OtherDamageNumber" };
	const char* const kOldNames[DamageNumber::kOwnerCount] = { "soDamageNumber", "soOtherDamageNumber" };

	// The singletons, field offsets and CMob status offsets differ per version; the code below is shared
	struct DamageAddresses {
		DWORD dwConfig;
		DWORD dwUserLocal;
		DWORD dwContext;
		DWORD dwSkillInfo;
		size_t nConfigKeyOffset; // CConfig
		size_t nCharacterIdOffset; // CUser
		size_t nSummonOwnerOffset; // CSummoned, the CUser there (TMS121 has the id itself, see CSummoned__MakeIncDecHPEffect_Hook)
		size_t nCharacterDataOffset; // CWvsContext
		size_t nPoisonOffset; // CMob, the status has the value, the skill that caused it and the end time
		size_t nWebOffset;
		size_t nAmbushOffset;
		size_t nVenomOffset;
		DWORD dwEffectHP;
		DWORD dwEffectMiss;
		DWORD dwMobNumberCall;
		DWORD dwMobMissCall;
		DWORD dwShowDamage;
		DWORD dwPoisonCall;
		DWORD dwVenomCall;
		DWORD dwAmbushCall;
		DWORD dwBurnedCall;
		DWORD dwDamagedCall;
		DWORD dwDamagedByMobCall;
		DWORD dwOnHit;
		DWORD dwOnStatSet;
		DWORD dwSetTemporaryStat;
		DWORD dwOnDamaged;
		DWORD dwMakeIncDecUser;
		DWORD dwOnEffect;
		DWORD dwMakeIncDecSummoned;
		DWORD dwGetSkillLevel;
	};
	const DamageAddresses kDamage113 = {
		0x00BF16EC, 0x00BF16E8, 0x00BED280, 0x00BED244,
		0x114, 0xF04, 0xB0, 0x2084,
		0x21C, 0x280, 0x2C0, 0x2D0,
		0x004381F0, 0x00438EC9, 0x0069BCF8, 0x0069BCDF,
		0x0069BC68, 0x0069A2DD, 0x0069A32B, 0x0069A379, 0x0069A3ED, 0x0069F60B, 0x006A3451,
		0x0069B616, 0x0069ED3C, 0x006A2860, 0x0069F5E9, 0x00948FDD, 0x00951694, 0x007AA6D3, 0x0076B36D,
	};
	const DamageAddresses kDamage121 = {
		0x00DA4018, 0x00DA4014, 0x00D9FB50, 0x00D9FB58,
		0x11C, 0x1704, 0xB4, 0x2098,
		0x224, 0x288, 0x2C8, 0x2D8,
		0x0043E3F0, 0x0043F0C2, 0x00726A19, 0x007269FE,
		0x00726956, 0x00724877, 0x007249A3, 0x007249F2, 0x00724A67, 0x0072A726, 0x0072F7BB,
		0x0072621C, 0x0072A344, 0x0072DF82, 0x0072A6F9, 0x00A89E5A, 0x00A94E10, 0x008851C9, 0x00828817,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const DamageAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kDamage121 : kDamage113;
	}
	static void** gConfig = nullptr;
	static void** gUserLocal = nullptr;
	static void** gContext = nullptr;
	static void** gSkillInfo = nullptr;

	const int kMobColor = 0;
	const int kHealColor = 1; // 2 is damage of a character
	const DWORD kFlamethrower = 5211004; // The only skill of the burned status

	// The Frija-v113 server writes who caused the damage behind the last field of the packet, see DamageCasterTail.java:
	// pairs of skill and character id, their count and this mark. Other servers don't, and the client never reads it
	const DWORD kCasterMark = 0x54534143;
	const DWORD kMaxCasters = 64;
	struct Caster {
		DWORD dwSkillId; // 0 if the packet only has one damage
		DWORD dwCharacterId;
	};
	const size_t kPacketBufferOffset = 0x8; // CInPacket
	const size_t kPacketLengthOffset = 0xC;
	const size_t kPacketReadOffset = 0x14;

	static bool bVisible[DamageNumber::kOwnerCount] = { true, true };
	static bool bLoaded = false;
	static bool bOptions = false; // Without the check boxes nobody could show the numbers again

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	void Load() {
		if (bLoaded) {
			return;
		}
		bLoaded = true;
		for (int i = 0; i < DamageNumber::kOwnerCount; i++) {
			bVisible[i] = Preference::Load(kPreferenceNames[i], kOldNames[i], bVisible[i], 1) != 0;
			if (!Preference::Save(kPreferenceNames[i], bVisible[i])) {
				DEBUG(L"Unable to save the damage number options");
			}
		}
	}

	// Every number shown inside a scope belongs to the character with this id, outside of them to the player.
	// The destructor also runs when the client throws
	const DWORD kPlayer = 0;
	const DWORD kUnknownCharacter = MAXDWORD; // Somebody else
	static DWORD dwOwner = kPlayer;

	class Scope {
	public:
		explicit Scope(DWORD dwCharacterId) : dwOld(dwOwner) {
			dwOwner = dwCharacterId;
		}
		~Scope() {
			dwOwner = dwOld;
		}
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
	private:
		const DWORD dwOld;
	};

	DWORD GetPlayerId() {
		return gUserLocal == nullptr || *gUserLocal == nullptr ? kPlayer : Field<DWORD>(*gUserLocal, Addresses().nCharacterIdOffset);
	}

	bool IsOther() {
		return dwOwner != kPlayer && dwOwner != GetPlayerId();
	}

	bool IsHidden() {
		Load();
		return bOptions && !bVisible[IsOther() ? DamageNumber::kOthers : DamageNumber::kSelf];
	}

	// int __thiscall CSkillInfo::GetSkillLevel(CSkillInfo *this, CharacterData *pCharacter, int nSkillID, SKILLENTRY **ppSkill), set in Install()
	static int(__thiscall* CSkillInfo__GetSkillLevel)(void* ecx, void* pCharacter, DWORD dwSkillId, void** ppSkill) = nullptr;

	// Only a guess for servers that don't tell who caused a status: it can't be the player without that skill
	bool HasSkill(DWORD dwSkillId) {
		void* pCharacter = gContext == nullptr || *gContext == nullptr ? nullptr : Field<void*>(*gContext, Addresses().nCharacterDataOffset);
		return dwSkillId != 0 && pCharacter != nullptr && gSkillInfo != nullptr && *gSkillInfo != nullptr &&
			CSkillInfo__GetSkillLevel(*gSkillInfo, pCharacter, dwSkillId, nullptr) > 0;
	}

	// Returns the number of casters, 0 without the mark
	DWORD GetCasters(void* iPacket, const Caster*& pCasters) {
		const BYTE* pBuffer = Field<const BYTE*>(iPacket, kPacketBufferOffset);
		const DWORD dwLength = Field<WORD>(iPacket, kPacketLengthOffset);
		const DWORD dwRead = Field<DWORD>(iPacket, kPacketReadOffset);
		const DWORD dwFooter = sizeof(DWORD) * 2;
		if (pBuffer == nullptr || dwRead > dwLength || dwLength - dwRead < dwFooter + sizeof(Caster)) {
			return 0;
		}
		const DWORD* pFooter = (const DWORD*)(pBuffer + dwLength - dwFooter);
		const DWORD dwCount = pFooter[0];
		if (pFooter[1] != kCasterMark || dwCount > kMaxCasters || dwCount * sizeof(Caster) > dwLength - dwRead - dwFooter) {
			return 0;
		}
		pCasters = (const Caster*)pFooter - dwCount;
		return dwCount;
	}

	// Who caused the status of a monster with a skill. Never freed, because the client may still use the hooks
	// while this dll is unloaded. The client reuses the memory of a monster, so a new one starts with ForgetCasters
	typedef std::pair<void*, DWORD> StatusKey;
	static std::map<StatusKey, DWORD>& casters = *new std::map<StatusKey, DWORD>();

	void RememberCasters(void* pMob, void* iPacket) {
		const Caster* pCasters = nullptr;
		const DWORD dwCount = GetCasters(iPacket, pCasters);
		for (DWORD i = 0; i < dwCount; i++) {
			casters[StatusKey(pMob, pCasters[i].dwSkillId)] = pCasters[i].dwCharacterId;
		}
	}

	void ForgetCasters(void* pMob) {
		casters.erase(casters.lower_bound(StatusKey(pMob, 0)), casters.upper_bound(StatusKey(pMob, MAXDWORD)));
	}

	DWORD GetStatusOwner(void* pMob, DWORD dwSkillId) {
		const auto it = casters.find(StatusKey(pMob, dwSkillId));
		return it != casters.end() ? it->second : HasSkill(dwSkillId) ? kPlayer : kUnknownCharacter;
	}

#pragma region Number
	// Only the damage of a monster has a skin: not what a character takes, and not the fields with their own rules.
	// The calls in CMob::ShowDamage are in Addresses().dwMobNumberCall and dwMobMissCall
	bool IsMobDamage(void* pReturnAddress, DWORD dwCall, int nColor) {
		return (DWORD)pReturnAddress == dwCall + 5 && nColor == kMobColor;
	}

	DWORD GetOwnerId() {
		return IsOther() ? dwOwner : GetPlayerId();
	}

	// void __thiscall CAnimationDisplayer::Effect_HP(void *this, int x, int y, int nValue, int nColor, int bCritical)
	static void(__thiscall* _Effect_HP)(void* ecx, int x, int y, int nValue, int nColor, int bCritical) = nullptr;
	void __fastcall Effect_HP_Hook(void* ecx, void* edx, int x, int y, int nValue, int nColor, int bCritical) {
		static int nDebug = 0;
		const bool bHidden = nColor != kHealColor && IsHidden();
		const bool bMob = IsMobDamage(_ReturnAddress(), Addresses().dwMobNumberCall, nColor);
		if (bHidden) {
			if (nDebug < 20) {
				DEBUG(L"Effect_HP hidden color=" + std::to_wstring(nColor) + L" owner=" + std::to_wstring(dwOwner) + L" player=" + std::to_wstring(GetPlayerId()));
				nDebug++;
			}
			return;
		}
		const bool bSkin = bMob && DamageSkin::ShowNumber(ecx, GetOwnerId(), !IsOther(), x, y, DamageCap::Decode(nValue), bCritical != 0);
		if (nDebug < 20) {
			DEBUG(L"Effect_HP x=" + std::to_wstring(x) + L" y=" + std::to_wstring(y) + L" value=" + std::to_wstring(nValue) + L" color=" + std::to_wstring(nColor) +
				L" mob=" + std::to_wstring(bMob) + L" skin=" + std::to_wstring(bSkin) + L" owner=" + std::to_wstring(dwOwner) + L" player=" + std::to_wstring(GetPlayerId()));
			nDebug++;
		}
		if (!bSkin) {
			_Effect_HP(ecx, x, y, nValue, nColor, bCritical);
		}
		if (nDebug <= 20) {
			DEBUG(L"Effect_HP returned");
		}
	}

	// void __thiscall CAnimationDisplayer::Effect_Miss(void *this, int x, int y, int nColor)
	static void(__thiscall* _Effect_Miss)(void* ecx, int x, int y, int nColor) = nullptr;
	void __fastcall Effect_Miss_Hook(void* ecx, void* edx, int x, int y, int nColor) {
		if (IsHidden()) {
			return;
		}
		if (!IsMobDamage(_ReturnAddress(), Addresses().dwMobMissCall, nColor) || !DamageSkin::ShowMiss(ecx, GetOwnerId(), !IsOther(), x, y)) {
			_Effect_Miss(ecx, x, y, nColor);
		}
	}
#pragma endregion

#pragma region Mob
	// TMS113 void __thiscall CMob::OnHit(CMob *this, unsigned int dwCharacterId, ...), 13 values
	// TMS121 adds a 14th value, bZigZagDamage, at the end
	static void(__thiscall* _CMob__OnHit)(void* ecx, DWORD dwCharacterId, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD,
		DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) = nullptr;
	void __fastcall CMob__OnHit_Hook(void* ecx, void* edx, DWORD dwCharacterId, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7,
		DWORD a8, DWORD a9, DWORD a10, DWORD a11, DWORD a12, DWORD a13) {
		Scope scope(dwCharacterId);
		_CMob__OnHit(ecx, dwCharacterId, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13);
	}
	static void(__thiscall* _CMob__OnHit121)(void* ecx, DWORD dwCharacterId, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD,
		DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) = nullptr;
	void __fastcall CMob__OnHit_Hook121(void* ecx, void* edx, DWORD dwCharacterId, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7,
		DWORD a8, DWORD a9, DWORD a10, DWORD a11, DWORD a12, DWORD a13, DWORD a14) {
		Scope scope(dwCharacterId);
		DEBUG(L"OnHit121 enter char=" + std::to_wstring(dwCharacterId));
		_CMob__OnHit121(ecx, dwCharacterId, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14);
		DEBUG(L"OnHit121 returned");
	}

	// void __thiscall CMob::ShowDamage(CMob *this, int nDamage, int nAttackIdx, int bCritical, int bHalfHeight[, int])
	// TMS121's ShowDamage takes a fifth argument
	static void(__thiscall* CMob__ShowDamage)(void* ecx, int, int, int, int) = nullptr;
	static void(__thiscall* CMob__ShowDamage121)(void* ecx, int, int, int, int, int) = nullptr;

	// CMob::Update shows the damage of a status every second (the calls are in Addresses())
	template <size_t nStatusOffset>
	void __fastcall ShowStatusDamage_Hook(void* ecx, void* edx, int nDamage, int nAttackIdx, int bCritical, int bHalfHeight) {
		Scope scope(GetStatusOwner(ecx, Field<DWORD>(ecx, nStatusOffset + sizeof(DWORD))));
		CMob__ShowDamage(ecx, nDamage, nAttackIdx, bCritical, bHalfHeight);
	}

	template <size_t nStatusOffset>
	void __fastcall ShowStatusDamage_Hook121(void* ecx, void* edx, int nDamage, int nAttackIdx, int bCritical, int bHalfHeight, int a5) {
		Scope scope(GetStatusOwner(ecx, Field<DWORD>(ecx, nStatusOffset + sizeof(DWORD))));
		CMob__ShowDamage121(ecx, nDamage, nAttackIdx, bCritical, bHalfHeight, a5);
	}

	void __fastcall ShowBurnedDamage_Hook(void* ecx, void* edx, int nDamage, int nAttackIdx, int bCritical, int bHalfHeight) {
		Scope scope(GetStatusOwner(ecx, kFlamethrower));
		CMob__ShowDamage(ecx, nDamage, nAttackIdx, bCritical, bHalfHeight);
	}

	void __fastcall ShowBurnedDamage_Hook121(void* ecx, void* edx, int nDamage, int nAttackIdx, int bCritical, int bHalfHeight, int a5) {
		Scope scope(GetStatusOwner(ecx, kFlamethrower));
		CMob__ShowDamage121(ecx, nDamage, nAttackIdx, bCritical, bHalfHeight, a5);
	}

	// TMS113 void __thiscall CMob::OnStatSet(CMob *this, CInPacket *iPacket)
	static void(__thiscall* _CMob__OnStatSet)(void* ecx, void* iPacket) = nullptr;
	void __fastcall CMob__OnStatSet_Hook(void* ecx, void* edx, void* iPacket) {
		RememberCasters(ecx, iPacket);
		_CMob__OnStatSet(ecx, iPacket);
	}

	// TMS113 void __thiscall CMob::SetTemporaryStat(CMob *this, CInPacket *iPacket, int nCalcDamageIndex), all of them when it appears
	static void(__thiscall* _CMob__SetTemporaryStat)(void* ecx, void* iPacket, int nCalcDamageIndex) = nullptr;
	void __fastcall CMob__SetTemporaryStat_Hook(void* ecx, void* edx, void* iPacket, int nCalcDamageIndex) {
		ForgetCasters(ecx);
		RememberCasters(ecx, iPacket);
		_CMob__SetTemporaryStat(ecx, iPacket, nCalcDamageIndex);
	}

	// TMS113 void __thiscall CMob::OnDamaged(CMob *this, CInPacket *iPacket)
	static DWORD dwPacketCaster = 0;
	static void(__thiscall* _CMob__OnDamaged)(void* ecx, void* iPacket) = nullptr;
	void __fastcall CMob__OnDamaged_Hook(void* ecx, void* edx, void* iPacket) {
		const Caster* pCasters = nullptr;
		dwPacketCaster = GetCasters(iPacket, pCasters) > 0 ? pCasters[0].dwCharacterId : 0;
		DEBUG(L"OnDamaged enter caster=" + std::to_wstring(dwPacketCaster));
		_CMob__OnDamaged(ecx, iPacket);
		DEBUG(L"OnDamaged returned");
		dwPacketCaster = 0;
	}

	// CMob::OnDamaged and the packet for a monster hit by another one. Without a caster in the packet it is the damage of
	// somebody else, because the client shows the damage of the player by itself. The only exception is shadow web
	bool IsOwnWeb(void* pMob) {
		const size_t nWebOffset = Addresses().nWebOffset;
		return Field<DWORD>(pMob, nWebOffset) != 0 && HasSkill(Field<DWORD>(pMob, nWebOffset + sizeof(DWORD)));
	}

	void __fastcall ShowPacketDamage_Hook(void* ecx, void* edx, int nDamage, int nAttackIdx, int bCritical, int bHalfHeight) {
		const DWORD dwCaster = dwPacketCaster;
		dwPacketCaster = 0;
		Scope scope(dwCaster != 0 ? dwCaster : IsOwnWeb(ecx) ? kPlayer : kUnknownCharacter);
		CMob__ShowDamage(ecx, nDamage, nAttackIdx, bCritical, bHalfHeight);
	}

	void __fastcall ShowPacketDamage_Hook121(void* ecx, void* edx, int nDamage, int nAttackIdx, int bCritical, int bHalfHeight, int a5) {
		const DWORD dwCaster = dwPacketCaster;
		dwPacketCaster = 0;
		Scope scope(dwCaster != 0 ? dwCaster : IsOwnWeb(ecx) ? kPlayer : kUnknownCharacter);
		DEBUG(L"ShowPacketDamage121 enter dmg=" + std::to_wstring(nDamage) + L" caster=" + std::to_wstring(dwCaster));
		CMob__ShowDamage121(ecx, nDamage, nAttackIdx, bCritical, bHalfHeight, a5);
		DEBUG(L"ShowPacketDamage121 returned");
	}
#pragma endregion

#pragma region User
	// void __thiscall CUser::MakeIncDecHPEffect(CUser *this, int nDelta[, int])
	static void(__thiscall* _CUser__MakeIncDecHPEffect)(void* ecx, int nDelta) = nullptr;
	static void(__thiscall* _CUser__MakeIncDecHPEffect121)(void* ecx, int nDelta, int a2) = nullptr;
	void __fastcall CUser__MakeIncDecHPEffect_Hook(void* ecx, void* edx, int nDelta) {
		Scope scope(Field<DWORD>(ecx, Addresses().nCharacterIdOffset));
		_CUser__MakeIncDecHPEffect(ecx, nDelta);
	}
	void __fastcall CUser__MakeIncDecHPEffect_Hook121(void* ecx, void* edx, int nDelta, int a2) {
		Scope scope(Field<DWORD>(ecx, Addresses().nCharacterIdOffset));
		_CUser__MakeIncDecHPEffect121(ecx, nDelta, a2);
	}

	// void __thiscall CUser::OnEffect(CUser *this, CInPacket *iPacket), one of the effects is a miss
	static void(__thiscall* _CUser__OnEffect)(void* ecx, void* iPacket) = nullptr;
	void __fastcall CUser__OnEffect_Hook(void* ecx, void* edx, void* iPacket) {
		Scope scope(Field<DWORD>(ecx, Addresses().nCharacterIdOffset));
		_CUser__OnEffect(ecx, iPacket);
	}

	// void __thiscall CSummoned::MakeIncDecHPEffect(CSummoned *this, int nDelta)
	static void(__thiscall* _CSummoned__MakeIncDecHPEffect)(void* ecx, int nDelta) = nullptr;
	void __fastcall CSummoned__MakeIncDecHPEffect_Hook(void* ecx, void* edx, int nDelta) {
		DWORD dwOwner = kPlayer;
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			// TMS121 CSummoned keeps the character id itself instead of the CUser pointer
			dwOwner = Field<DWORD>(ecx, Addresses().nSummonOwnerOffset);
		}
		else {
			void* pOwner = Field<void*>(ecx, Addresses().nSummonOwnerOffset);
			dwOwner = pOwner != nullptr ? Field<DWORD>(pOwner, Addresses().nCharacterIdOffset) : kPlayer;
		}
		Scope scope(dwOwner);
		_CSummoned__MakeIncDecHPEffect(ecx, nDelta);
	}
#pragma endregion

	struct ShowDamageCall {
		DWORD dwCall;
		void(__fastcall* pHook)(void* ecx, void* edx, int, int, int, int);
	};
	// The status offsets are template arguments, so each version instantiates its own hooks
	const ShowDamageCall kShowDamageCalls113[] = {
		{ 0x0069A2DD, ShowStatusDamage_Hook<0x21C> },
		{ 0x0069A32B, ShowStatusDamage_Hook<0x2D0> },
		{ 0x0069A379, ShowStatusDamage_Hook<0x2C0> },
		{ 0x0069A3ED, ShowBurnedDamage_Hook },
		{ 0x0069F60B, ShowPacketDamage_Hook },
		{ 0x006A3451, ShowPacketDamage_Hook },
	};
	const ShowDamageCall kShowDamageCalls121[] = {
		{ 0x00724877, reinterpret_cast<void(__fastcall*)(void*, void*, int, int, int, int)>(ShowStatusDamage_Hook121<0x224>) },
		{ 0x007249A3, reinterpret_cast<void(__fastcall*)(void*, void*, int, int, int, int)>(ShowStatusDamage_Hook121<0x2D8>) },
		{ 0x007249F2, reinterpret_cast<void(__fastcall*)(void*, void*, int, int, int, int)>(ShowStatusDamage_Hook121<0x2C8>) },
		{ 0x00724A67, reinterpret_cast<void(__fastcall*)(void*, void*, int, int, int, int)>(ShowBurnedDamage_Hook121) },
		{ 0x0072A726, reinterpret_cast<void(__fastcall*)(void*, void*, int, int, int, int)>(ShowPacketDamage_Hook121) },
		{ 0x0072F7BB, reinterpret_cast<void(__fastcall*)(void*, void*, int, int, int, int)>(ShowPacketDamage_Hook121) },
	};
	const ShowDamageCall* ShowDamageCalls(size_t& nCount) {
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			nCount = _countof(kShowDamageCalls121);
			return kShowDamageCalls121;
		}
		nCount = _countof(kShowDamageCalls113);
		return kShowDamageCalls113;
	}

	bool IsCallTo(DWORD dwCall, DWORD dwTarget) {
		return *(const BYTE*)dwCall == 0xE8 && dwCall + 5 + *(const DWORD*)(dwCall + 1) == dwTarget;
	}

	bool WriteCall(DWORD dwCall, void* pTarget) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwCall, 5, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)(dwCall + 1) = (DWORD)pTarget - (dwCall + 5);
		VirtualProtect((void*)dwCall, 5, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwCall, 5);
		return true;
	}

	// Nothing is changed unless every function is where it should be
	bool CheckClient() {
		const DamageAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		struct CodeCheck {
			DWORD dwAddress;
			BYTE code[5];
		};
		const CodeCheck functions113[] = {
			{ a.dwEffectHP, { 0xB8, 0x6F, 0x35, 0xAA, 0x00 } },
			{ a.dwEffectMiss, { 0xB8, 0x9C, 0x35, 0xAA, 0x00 } },
			{ a.dwOnHit, { 0xB8, 0xEC, 0xBF, 0xAC, 0x00 } },
			{ a.dwOnStatSet, { 0xB8, 0x34, 0xC3, 0xAC, 0x00 } },
			{ a.dwSetTemporaryStat, { 0x55, 0x8B, 0xEC, 0x83, 0xEC } },
			{ a.dwOnDamaged, { 0x53, 0x56, 0x57, 0x8B, 0x7C } },
			{ a.dwMakeIncDecUser, { 0x8B, 0x44, 0x24, 0x04, 0x85 } },
			{ a.dwOnEffect, { 0xB8, 0x30, 0x16, 0xB0, 0x00 } },
			{ a.dwMakeIncDecSummoned, { 0x83, 0x7C, 0x24, 0x04, 0x00 } },
			{ a.dwGetSkillLevel, { 0x55, 0x8B, 0xEC, 0x51, 0x8B } },
		};
		const CodeCheck functions121[] = {
			{ a.dwEffectHP, { 0xB8, 0x5F, 0x72, 0xC2, 0x00 } },
			{ a.dwEffectMiss, { 0xB8, 0x8C, 0x72, 0xC2, 0x00 } },
			{ a.dwOnHit, { 0xB8, 0x04, 0x62, 0xC5, 0x00 } },
			{ a.dwOnStatSet, { 0xB8, 0x40, 0x65, 0xC5, 0x00 } },
			{ a.dwSetTemporaryStat, { 0x55, 0x8B, 0xEC, 0x83, 0xEC } },
			{ a.dwOnDamaged, { 0x55, 0x8B, 0xEC, 0x51, 0x53 } },
			{ a.dwMakeIncDecUser, { 0x55, 0x8B, 0xEC, 0x83, 0xEC } },
			{ a.dwOnEffect, { 0xB8, 0x07, 0x3B, 0xC9, 0x00 } },
			{ a.dwMakeIncDecSummoned, { 0x55, 0x8B, 0xEC, 0x83, 0xEC } },
			{ a.dwGetSkillLevel, { 0x55, 0x8B, 0xEC, 0x51, 0x51 } },
		};
		const CodeCheck* functions = bIs121 ? functions121 : functions113;
		const size_t nFunctions = bIs121 ? _countof(functions121) : _countof(functions113);
		for (size_t i = 0; i < nFunctions; i++) {
			if (memcmp((const void*)functions[i].dwAddress, functions[i].code, sizeof(functions[i].code)) != 0) {
				return false;
			}
		}
		size_t nCalls;
		const ShowDamageCall* calls = ShowDamageCalls(nCalls);
		for (size_t i = 0; i < nCalls; i++) {
			if (!IsCallTo(calls[i].dwCall, a.dwShowDamage)) {
				return false;
			}
		}
		return IsCallTo(a.dwMobNumberCall, a.dwEffectHP) && IsCallTo(a.dwMobMissCall, a.dwEffectMiss);
	}

	bool Install() {
		if (!CheckClient()) {
			DEBUG(L"Unable to match the damage number functions of the client");
			return false;
		}
		const DamageAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		gConfig = reinterpret_cast<void**>(a.dwConfig);
		gUserLocal = reinterpret_cast<void**>(a.dwUserLocal);
		gContext = reinterpret_cast<void**>(a.dwContext);
		gSkillInfo = reinterpret_cast<void**>(a.dwSkillInfo);
		CSkillInfo__GetSkillLevel = reinterpret_cast<int(__thiscall*)(void* ecx, void* pCharacter, DWORD dwSkillId, void** ppSkill)>(a.dwGetSkillLevel);
		CMob__ShowDamage = reinterpret_cast<void(__thiscall*)(void* ecx, int, int, int, int)>(a.dwShowDamage);
		CMob__ShowDamage121 = reinterpret_cast<void(__thiscall*)(void* ecx, int, int, int, int, int)>(a.dwShowDamage);
		size_t nCalls;
		const ShowDamageCall* calls = ShowDamageCalls(nCalls);
		for (size_t i = 0; i < nCalls; i++) {
			if (!WriteCall(calls[i].dwCall, calls[i].pHook)) {
				return false;
			}
		}
		SADDR(&_Effect_HP, a.dwEffectHP);
		SADDR(&_Effect_Miss, a.dwEffectMiss);
		SADDR(&_CMob__OnHit, a.dwOnHit);
		SADDR(&_CMob__OnHit121, a.dwOnHit);
		SADDR(&_CMob__OnStatSet, a.dwOnStatSet);
		SADDR(&_CMob__SetTemporaryStat, a.dwSetTemporaryStat);
		SADDR(&_CMob__OnDamaged, a.dwOnDamaged);
		SADDR(&_CUser__MakeIncDecHPEffect, a.dwMakeIncDecUser);
		SADDR(&_CUser__MakeIncDecHPEffect121, a.dwMakeIncDecUser);
		SADDR(&_CUser__OnEffect, a.dwOnEffect);
		SADDR(&_CSummoned__MakeIncDecHPEffect, a.dwMakeIncDecSummoned);
		bool ok = SHOOK(true, &_Effect_HP, Effect_HP_Hook) &&
			SHOOK(true, &_Effect_Miss, Effect_Miss_Hook) &&
			SHOOK(true, &_CMob__OnStatSet, CMob__OnStatSet_Hook) &&
			SHOOK(true, &_CMob__SetTemporaryStat, CMob__SetTemporaryStat_Hook) &&
			SHOOK(true, &_CMob__OnDamaged, CMob__OnDamaged_Hook) &&
			SHOOK(true, &_CUser__OnEffect, CUser__OnEffect_Hook) &&
			SHOOK(true, &_CSummoned__MakeIncDecHPEffect, CSummoned__MakeIncDecHPEffect_Hook);
		// The OnHit and MakeIncDecHPEffect signatures differ per version
		ok = ok && (bIs121
			? SHOOK(true, &_CMob__OnHit121, CMob__OnHit_Hook121) && SHOOK(true, &_CUser__MakeIncDecHPEffect121, CUser__MakeIncDecHPEffect_Hook121)
			: SHOOK(true, &_CMob__OnHit, CMob__OnHit_Hook) && SHOOK(true, &_CUser__MakeIncDecHPEffect, CUser__MakeIncDecHPEffect_Hook));
		return ok;
	}
}

namespace DamageNumber {
	bool Hook() {
		static const bool bHooked = Install();
		return bHooked;
	}

	bool AddOptions() {
		bOptions = Hook();
		return bOptions;
	}

	bool IsVisible(Owner owner) {
		Load();
		return bVisible[owner];
	}

	void SetVisible(Owner owner, bool bNew) {
		Load();
		bVisible[owner] = bNew;
	}

	void Save() {
		for (int i = 0; i < kOwnerCount; i++) {
			if (!Preference::Save(kPreferenceNames[i], bVisible[i])) {
				DEBUG(L"Unable to save the damage number options");
			}
		}
	}
}
