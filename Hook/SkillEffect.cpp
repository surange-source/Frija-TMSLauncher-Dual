#include "pch.h"
#include "Gr2D.h"
#include "Preference.h"
#include "SkillEffect.h"
#include "Resources/ClientVersion.h"

#include <unordered_map>

namespace {
	// Saved in the launcher's own registry key, see Preference. The old names are where the client kept them
	const char* const kPreferenceNames[SkillEffect::kOwnerCount] = { "SkillEffect", "OtherSkillEffect" };
	const char* const kOldNames[SkillEffect::kOwnerCount] = { "soSkillEffect", "soOtherSkillEffect" };

	// The client addresses, globals and field offsets that differ per version; the code below is shared
	struct SkillAddresses {
		DWORD dwGr2D; // The g_gr singleton
		DWORD dwConfig; // TSingleton<CConfig>::ms_pInstance
		DWORD dwUserLocal; // TSingleton<CUserLocal>::ms_pInstance
		size_t nConfigKeyOffset; // CConfig: the HKEY of the global options
		size_t nCharacterIdOffset; // CUser
		size_t nAreaLayersOffset; // AFFECTEDAREA
		size_t nBulletEffectOffset; // NormalBullet: its layer is loaded from this path
		size_t nMagicBulletEffectOffset; // MagicBullet, TMS121 only
		DWORD dwMagicBulletVTable; // TMS121 only
		DWORD dwLoadLayer;
		DWORD dwLoadLayerPath;
		DWORD dwCUserLoadLayer;
		DWORD dwRegisterFalling;
		DWORD dwRegisterExplosion;
		DWORD dwRegisterFootHold;
		DWORD dwMobAddDamageInfo;
		DWORD dwHitEffectAddTail;
		DWORD dwMobLoadLayer;
		DWORD dwOnUserRemotePacket;
		DWORD dwOnUserEnterField;
		DWORD dwUserRemoteUpdate;
		DWORD dwOnSummonedPacket;
		DWORD dwMakeFog;
		DWORD dwMakeSmoke; // TMS121: MakeLayer_Fog_OneTile
		DWORD dwFogCalls[4];
		size_t nFogCalls;
		DWORD dwSmokeCalls[4];
		size_t nSmokeCalls;
		DWORD dwHitEffectCalls[2];
	};
	const SkillAddresses kSkill113 = {
		0x00BF66FC, 0x00BF16EC, 0x00BF16E8,
		0x114, 0xF04, 0x3C, 0x20, 0, 0,
		0x0043EF1E, 0x0043ED4F, 0x0095B493, 0x00436993, 0x00436E3F, 0x004371B4,
		0x0069D9CA, 0x006A4ED7, 0x0069BE03,
		0x00991CD9, 0x00991913, 0x009A06A8, 0x00952D6C,
		0x00432F52, 0x004331FA,
		{ 0x004327D7 }, 1, { 0x00432678 }, 1,
		{ 0x0069AE71, 0x0069AF07 },
	};
	const SkillAddresses kSkill121 = {
		0x00DAAA78, 0x00DA4018, 0x00DA4014,
		0x11C, 0x1704, 0x40, 0x3C, 0x48, 0x00CAAE5C,
		0x00446C68, 0x00446A99, 0x00AA01C2, 0x0043C8AF, 0x0043CD5B, 0x0043D0D0,
		0x0072899B, 0x007334C0, 0x00726B24,
		0x00AE9621, 0x00AE91A4, 0x00AF9285, 0x00A96D7F,
		0x0043876E, 0x00438A16,
		{ 0x00437791, 0x00437965, 0x004380F7 }, 3, { 0x00437BB3, 0x00437CE4, 0x00437E14, 0x00437F9A }, 4,
		{ 0x0072569C, 0x00725734 },
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const SkillAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kSkill121 : kSkill113;
	}
	const size_t kAreaOwnerOffset = 0x8; // AFFECTEDAREA, the same in both versions

	// The singletons, set in Hook()
	static void** gGr2D = nullptr;
	static void** gConfig = nullptr;
	static void** gUserLocal = nullptr;

	static int nOpacity[SkillEffect::kOwnerCount] = { 100, 100 };
	static bool bLoaded = false;

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	void Load() {
		if (bLoaded) {
			return;
		}
		bLoaded = true;
		for (int i = 0; i < SkillEffect::kOwnerCount; i++) {
			nOpacity[i] = Preference::Load(kPreferenceNames[i], kOldNames[i], nOpacity[i], 100);
			if (!Preference::Save(kPreferenceNames[i], nOpacity[i])) {
				DEBUG(L"Unable to save the skill effect opacity");
			}
		}
	}

	// Every layer loaded inside a scope belongs to its owner. The destructor also runs when the client throws
	struct State {
		bool bOthers;
		bool bSkill; // Only these layers are changed
	};
	static State state = {};

	class Scope {
	public:
		Scope(bool bOthers, bool bSkill) : old(state) {
			state.bOthers = bOthers;
			state.bSkill = bSkill;
		}
		~Scope() {
			state = old;
		}
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
	private:
		const State old;
	};

	// An animation that loads its layers later, in its own update. The list nodes of the client are
	// reused, so a new animation always replaces the state of the old one.
	// Never freed, because the client may still use the hooks while this dll is unloaded
	static std::unordered_map<void*, State>& states = *new std::unordered_map<void*, State>();

	void Remember(void* pInfo) {
		if (state.bOthers || state.bSkill) {
			states[pInfo] = state;
		}
		else {
			states.erase(pInfo);
		}
	}

	State Recall(void* pInfo) {
		const auto it = states.find(pInfo);
		return it == states.end() ? State{} : it->second;
	}

	// Monster skills are in Skill/MobSkill.img, and a summon is a creature and not an effect
	bool IsSkillPath(const wchar_t* path) {
		return path != nullptr && _wcsnicmp(path, L"Skill/", 6) == 0 && _wcsnicmp(path + 6, L"MobSkill", 8) != 0 &&
			wcsstr(path, L"/summon/") == nullptr;
	}

	// The client passes Ztl_bstr_t as a pointer to its data, which starts with the string
	bool IsSkillPath(const wchar_t* const* ppData) {
		return ppData != nullptr && IsSkillPath(*ppData);
	}

	bool IsOtherCharacter(DWORD dwCharacterId) {
		return dwCharacterId != 0 && gUserLocal != nullptr && *gUserLocal != nullptr && Field<DWORD>(*gUserLocal, Addresses().nCharacterIdOffset) != dwCharacterId;
	}

	// The effect path of a bullet: NormalBullet and MagicBullet store it at different offsets in TMS121
	size_t BulletEffectOffset(void* pBullet) {
		const SkillAddresses& a = Addresses();
		if (ClientVersion::Get() == ClientVersion::Id::V121 && *(const DWORD*)pBullet == a.dwMagicBulletVTable) {
			return a.nMagicBulletEffectOffset;
		}
		return a.nBulletEffectOffset;
	}

#pragma region Layer
	// TMS113 IWzGr2DLayerPtr* __cdecl CAnimationDisplayer::LoadLayer(IWzGr2DLayerPtr *result, IWzProperty *pProp, int bFlip,
	//	IWzVector2D *pOrigin, int rx, int ry, IWzGr2DLayer *pOverlay, int z, int alpha, int nMag)
	static void** (__cdecl* _LoadLayer)(void** result, void* pProp, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) = nullptr;
	void** __cdecl LoadLayer_Hook(void** result, void* pProp, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7, DWORD a8, DWORD a9, DWORD a10) {
		void** ret = _LoadLayer(result, pProp, a3, a4, a5, a6, a7, a8, a9, a10);
		if (state.bSkill && ret != nullptr && *ret != nullptr && gGr2D != nullptr && *gGr2D != nullptr && Gr2D::HookLayer(*gGr2D)) {
			Load();
			Gr2D::SetLayerOpacity(*ret, &nOpacity[state.bOthers ? SkillEffect::kOthers : SkillEffect::kSelf]);
		}
		return ret;
	}

	// The same with a path, it calls the one above
	static void** (__cdecl* _LoadLayerPath)(void** result, const wchar_t* path, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) = nullptr;
	void** __cdecl LoadLayerPath_Hook(void** result, const wchar_t* path, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7, DWORD a8, DWORD a9, DWORD a10) {
		Scope scope(state.bOthers, IsSkillPath(path));
		return _LoadLayerPath(result, path, a3, a4, a5, a6, a7, a8, a9, a10);
	}

	// TMS113 int __thiscall CUser::LoadLayer(CUser *this, Ztl_bstr_t sUOL, int bFlip, USERLAYER *pLayer, int *pDelay)
	static DWORD(__thiscall* _CUser__LoadLayer)(void* ecx, const wchar_t** path, DWORD, DWORD, DWORD) = nullptr;
	DWORD __fastcall CUser__LoadLayer_Hook(void* ecx, void* edx, const wchar_t** path, DWORD a2, DWORD a3, DWORD a4) {
		Scope scope(state.bOthers, IsSkillPath(path));
		return _CUser__LoadLayer(ecx, path, a2, a3, a4);
	}
#pragma endregion

#pragma region Animation
	// TMS113 void __thiscall CAnimationDisplayer::RegisterFallingAnimation(void *this, const wchar_t *sUOL, ...)
	static void(__thiscall* _RegisterFalling)(void* ecx, const wchar_t* path, DWORD, DWORD, DWORD) = nullptr;
	void __fastcall RegisterFalling_Hook(void* ecx, void* edx, const wchar_t* path, DWORD a2, DWORD a3, DWORD a4) {
		Scope scope(state.bOthers, IsSkillPath(path));
		_RegisterFalling(ecx, path, a2, a3, a4);
	}

	// TMS113 void __thiscall CAnimationDisplayer::RegisterExplosionAnimation(void *this, const wchar_t *sUOL, RECT *pRect)
	static void(__thiscall* _RegisterExplosion)(void* ecx, const wchar_t* path, DWORD) = nullptr;
	void __fastcall RegisterExplosion_Hook(void* ecx, void* edx, const wchar_t* path, DWORD a2) {
		Scope scope(state.bOthers, IsSkillPath(path));
		_RegisterExplosion(ecx, path, a2);
	}

	// TMS113 void __thiscall CAnimationDisplayer::RegisterFootHoldAnimation(void *this, const wchar_t *sUOL, ...)
	static void(__thiscall* _RegisterFootHold)(void* ecx, const wchar_t* path, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) = nullptr;
	void __fastcall RegisterFootHold_Hook(void* ecx, void* edx, const wchar_t* path, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7) {
		Scope scope(state.bOthers, IsSkillPath(path));
		_RegisterFootHold(ecx, path, a2, a3, a4, a5, a6, a7);
	}

	enum Animation {
		kBullet,
		kMagicBullet,
		kFalling,
		kExplosion,
		kChainLightning,
		kAnimationCount
	};

	struct AnimationAddress {
		DWORD dwAddTail; // INFO* __thiscall ZList<INFO>::AddTail(void *this)
		DWORD dwUpdate; // int __thiscall INFO::Update(INFO *this, int tCurTime), not 0 when it is finished
	};
	const AnimationAddress kAnimations113[kAnimationCount] = {
		{ 0x0044780D, 0x0043FB9E },
		{ 0x00447CAB, 0x00440C22 },
		{ 0x00447FBF, 0x004416C1 },
		{ 0x00448149, 0x00441AD6 },
		{ 0x004482D3, 0x0044401E },
	};
	// In TMS121 the bullets are CBullet objects of one list; NormalBullet and MagicBullet
	// share its AddTail and CallUpdate, so they are hooked once (see Hook())
	const AnimationAddress kAnimations121[kAnimationCount] = {
		{ 0x00452139, 0x00479DE2 },
		{ 0x00452139, 0x00479DE2 },
		{ 0x00451377, 0x00449BA4 },
		{ 0x00451501, 0x00449FB9 },
		{ 0x0045168B, 0x0044DF82 },
	};
	const AnimationAddress* Animations() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kAnimations121 : kAnimations113;
	}
	typedef void* (__thiscall* AddTail_t)(void* ecx);
	typedef int(__thiscall* Update_t)(void* ecx, int tCurTime);
	static AddTail_t _AddTail[kAnimationCount] = {};
	static Update_t _Update[kAnimationCount] = {};

	template <int N>
	void* __fastcall AddTail_Hook(void* ecx, void* edx) {
		void* pInfo = _AddTail[N](ecx);
		Remember(pInfo);
		return pInfo;
	}

	template <int N>
	int __fastcall Update_Hook(void* ecx, void* edx, int tCurTime) {
		const State info = Recall(ecx);
		Scope scope(info.bOthers, N == kBullet ? IsSkillPath(Field<const wchar_t**>(ecx, BulletEffectOffset(ecx))) : info.bSkill);
		const int nResult = _Update[N](ecx, tCurTime);
		if (nResult != 0) {
			states.erase(ecx);
		}
		return nResult;
	}

	template <int N>
	bool HookAnimation() {
		SADDR(&_AddTail[N], Animations()[N].dwAddTail);
		SADDR(&_Update[N], Animations()[N].dwUpdate);
		return SHOOK(true, &_AddTail[N], AddTail_Hook<N>) && SHOOK(true, &_Update[N], Update_Hook<N>);
	}
#pragma endregion

#pragma region Mob
	// TMS113 void __thiscall CMob::AddDamageInfo(CMob *this, unsigned int dwCharacterId, ...), 17 values. Adds the hit effect
	static void(__thiscall* _CMob__AddDamageInfo)(void* ecx, DWORD dwCharacterId,
		DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD,
		DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) = nullptr;
	void __fastcall CMob__AddDamageInfo_Hook(void* ecx, void* edx, DWORD dwCharacterId,
		DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7, DWORD a8, DWORD a9,
		DWORD a10, DWORD a11, DWORD a12, DWORD a13, DWORD a14, DWORD a15, DWORD a16, DWORD a17) {
		Scope scope(IsOtherCharacter(dwCharacterId), false);
		_CMob__AddDamageInfo(ecx, dwCharacterId, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17);
	}

	// TMS113 HITEFFECT* __thiscall ZList<CMob::HITEFFECT>::AddTail(void *this)
	static void* (__thiscall* _HitEffect__AddTail)(void* ecx) = nullptr;
	void* __fastcall HitEffect__AddTail_Hook(void* ecx, void* edx) {
		void* pHitEffect = _HitEffect__AddTail(ecx);
		Remember(pHitEffect);
		return pHitEffect;
	}

	// IWzGr2DLayerPtr* __thiscall CMob::LoadLayer(CMob *this, IWzGr2DLayerPtr *result, Ztl_bstr_t sUOL, ...), set in Hook()
	// TMS113 takes six stack DWORDs (result, Ztl_bstr_t, int, long, long, int); TMS121 takes seven
	// (result, Ztl_bstr_t, int, long, long, long, long). The extra value has to be forwarded and
	// cleaned, otherwise the stack is off by one DWORD after every hit effect and CMob::Update
	// crashes while showing the next one.
	static void* pCurHitEffect = nullptr;
	static DWORD(__thiscall* _CMob__LoadLayer113)(void* ecx, DWORD, const wchar_t** path, DWORD, DWORD, DWORD, DWORD) = nullptr;
	static DWORD(__thiscall* _CMob__LoadLayer121)(void* ecx, DWORD, const wchar_t** path, DWORD, DWORD, DWORD, DWORD, DWORD) = nullptr;
	DWORD __fastcall CMob__LoadLayer_Hook113(void* ecx, void* edx, DWORD a1, const wchar_t** path, DWORD a3, DWORD a4, DWORD a5, DWORD a6) {
		const bool bOthers = pCurHitEffect != nullptr ? Recall(pCurHitEffect).bOthers : state.bOthers;
		pCurHitEffect = nullptr;
		Scope scope(bOthers, IsSkillPath(path));
		return _CMob__LoadLayer113(ecx, a1, path, a3, a4, a5, a6);
	}
	DWORD __fastcall CMob__LoadLayer_Hook121(void* ecx, void* edx, DWORD a1, const wchar_t** path, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7) {
		const bool bOthers = pCurHitEffect != nullptr ? Recall(pCurHitEffect).bOthers : state.bOthers;
		pCurHitEffect = nullptr;
		Scope scope(bOthers, IsSkillPath(path));
		return _CMob__LoadLayer121(ecx, a1, path, a3, a4, a5, a6, a7);
	}

	// CMob::Update shows the hit effects in these two calls, the HITEFFECT is in esi
	__declspec(naked) void LoadHitEffect113() {
		__asm {
			mov pCurHitEffect, esi
			jmp CMob__LoadLayer_Hook113
		}
	}
	__declspec(naked) void LoadHitEffect121() {
		__asm {
			mov pCurHitEffect, esi
			jmp CMob__LoadLayer_Hook121
		}
	}
#pragma endregion

#pragma region User
	// TMS113 void __thiscall CUserPool::OnUserRemotePacket(CUserPool *this, int nType, CInPacket *iPacket)
	static void(__thiscall* _CUserPool__OnUserRemotePacket)(void* ecx, int nType, void* iPacket) = nullptr;
	void __fastcall CUserPool__OnUserRemotePacket_Hook(void* ecx, void* edx, int nType, void* iPacket) {
		Scope scope(true, false);
		_CUserPool__OnUserRemotePacket(ecx, nType, iPacket);
	}

	// TMS113 void __thiscall CUserPool::OnUserEnterField(CUserPool *this, CInPacket *iPacket)
	static void(__thiscall* _CUserPool__OnUserEnterField)(void* ecx, void* iPacket) = nullptr;
	void __fastcall CUserPool__OnUserEnterField_Hook(void* ecx, void* edx, void* iPacket) {
		Scope scope(true, false);
		_CUserPool__OnUserEnterField(ecx, iPacket);
	}

	// TMS113 void __thiscall CUserRemote::Update(CUserRemote *this)
	static void(__thiscall* _CUserRemote__Update)(void* ecx) = nullptr;
	void __fastcall CUserRemote__Update_Hook(void* ecx, void* edx) {
		Scope scope(true, false);
		_CUserRemote__Update(ecx);
	}

	// TMS113 void __thiscall CUser::OnSummonedPacket(CUser *this, int nType, CInPacket *iPacket)
	static void(__thiscall* _CUser__OnSummonedPacket)(void* ecx, int nType, void* iPacket) = nullptr;
	void __fastcall CUser__OnSummonedPacket_Hook(void* ecx, void* edx, int nType, void* iPacket) {
		Scope scope(IsOtherCharacter(Field<DWORD>(ecx, Addresses().nCharacterIdOffset)), false);
		_CUser__OnSummonedPacket(ecx, nType, iPacket);
	}
#pragma endregion

#pragma region AffectedArea
	// Mist and smoke of a player skill. The calls for monster skills and items aren't changed.
	// void __thiscall CAffectedAreaPool::MakeLayer_Fog(void *this, ZArray<IWzGr2DLayerPtr> *apLayer, ...)
	// In TMS121 the makers are MakeLayer_Fog and MakeLayer_Fog_OneTile, called from several places
	typedef void(__thiscall* MakeLayer_t)(void* ecx, void* apLayer, DWORD, DWORD);

	// The two makers, set in Hook() because their addresses differ per version
	static MakeLayer_t pMakeFog = nullptr;
	static MakeLayer_t pMakeSmoke = nullptr;

	void __fastcall MakeFog_Hook(void* ecx, void* edx, void* apLayer, DWORD a2, DWORD a3) {
		void* pArea = (BYTE*)apLayer - Addresses().nAreaLayersOffset;
		Scope scope(IsOtherCharacter(Field<DWORD>(pArea, kAreaOwnerOffset)), true);
		pMakeFog(ecx, apLayer, a2, a3);
	}

	void __fastcall MakeSmoke_Hook(void* ecx, void* edx, void* apLayer, DWORD a2, DWORD a3) {
		void* pArea = (BYTE*)apLayer - Addresses().nAreaLayersOffset;
		Scope scope(IsOtherCharacter(Field<DWORD>(pArea, kAreaOwnerOffset)), true);
		pMakeSmoke(ecx, apLayer, a2, a3);
	}
#pragma endregion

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
		const SkillAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		struct CodeCheck {
			DWORD dwAddress;
			BYTE code[5];
		};
		const CodeCheck functions113[] = {
			{ a.dwLoadLayer, { 0xB8, 0xDF, 0x43, 0xAA, 0x00 } },
			{ a.dwLoadLayerPath, { 0xB8, 0x2B, 0x43, 0xAA, 0x00 } },
			{ a.dwCUserLoadLayer, { 0xB8, 0xAF, 0x25, 0xB0, 0x00 } },
			{ a.dwMobLoadLayer, { 0xB8, 0x86, 0xC1, 0xAC, 0x00 } },
			{ a.dwRegisterFalling, { 0xB8, 0xD0, 0x31, 0xAA, 0x00 } },
			{ a.dwRegisterExplosion, { 0xB8, 0x5C, 0x32, 0xAA, 0x00 } },
			{ a.dwRegisterFootHold, { 0xB8, 0xA0, 0x32, 0xAA, 0x00 } },
			{ Animations()[kBullet].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kBullet].dwUpdate, { 0xB8, 0x54, 0x46, 0xAA, 0x00 } },
			{ Animations()[kMagicBullet].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kMagicBullet].dwUpdate, { 0xB8, 0x68, 0x47, 0xAA, 0x00 } },
			{ Animations()[kFalling].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kFalling].dwUpdate, { 0xB8, 0x13, 0x48, 0xAA, 0x00 } },
			{ Animations()[kExplosion].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kExplosion].dwUpdate, { 0xB8, 0x50, 0x48, 0xAA, 0x00 } },
			{ Animations()[kChainLightning].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kChainLightning].dwUpdate, { 0xB8, 0x20, 0x4C, 0xAA, 0x00 } },
			{ a.dwMobAddDamageInfo, { 0xB8, 0x94, 0xC2, 0xAC, 0x00 } },
			{ a.dwHitEffectAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ a.dwOnUserRemotePacket, { 0x56, 0x57, 0x8B, 0x7C, 0x24 } },
			{ a.dwOnUserEnterField, { 0xB8, 0xA0, 0x4C, 0xB0, 0x00 } },
			{ a.dwUserRemoteUpdate, { 0xB8, 0x40, 0x59, 0xB0, 0x00 } },
			{ a.dwOnSummonedPacket, { 0xB8, 0x70, 0x16, 0xB0, 0x00 } },
		};
		const CodeCheck functions121[] = {
			{ a.dwLoadLayer, { 0xB8, 0x8F, 0x84, 0xC2, 0x00 } },
			{ a.dwLoadLayerPath, { 0xB8, 0xDB, 0x83, 0xC2, 0x00 } },
			{ a.dwCUserLoadLayer, { 0xB8, 0x97, 0x4B, 0xC9, 0x00 } },
			{ a.dwMobLoadLayer, { 0xB8, 0xA1, 0x63, 0xC5, 0x00 } },
			{ a.dwRegisterFalling, { 0xB8, 0x44, 0x6E, 0xC2, 0x00 } },
			{ a.dwRegisterExplosion, { 0xB8, 0xD0, 0x6E, 0xC2, 0x00 } },
			{ a.dwRegisterFootHold, { 0xB8, 0x14, 0x6F, 0xC2, 0x00 } },
			{ Animations()[kBullet].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kBullet].dwUpdate, { 0x56, 0x8B, 0x74, 0x24, 0x08 } },
			{ Animations()[kFalling].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kFalling].dwUpdate, { 0xB8, 0x43, 0x8A, 0xC2, 0x00 } },
			{ Animations()[kExplosion].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kExplosion].dwUpdate, { 0xB8, 0x80, 0x8A, 0xC2, 0x00 } },
			{ Animations()[kChainLightning].dwAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ Animations()[kChainLightning].dwUpdate, { 0xB8, 0xC0, 0x91, 0xC2, 0x00 } },
			{ a.dwMobAddDamageInfo, { 0xB8, 0xF4, 0x64, 0xC5, 0x00 } },
			{ a.dwHitEffectAddTail, { 0x56, 0x8B, 0xF1, 0x6A, 0x00 } },
			{ a.dwOnUserRemotePacket, { 0x56, 0x57, 0x8B, 0x7C, 0x24 } },
			{ a.dwOnUserEnterField, { 0xB8, 0x68, 0x7D, 0xC9, 0x00 } },
			{ a.dwUserRemoteUpdate, { 0xB8, 0x30, 0x8A, 0xC9, 0x00 } },
			{ a.dwOnSummonedPacket, { 0xB8, 0x48, 0x3B, 0xC9, 0x00 } },
		};
		const CodeCheck* functions = bIs121 ? functions121 : functions113;
		const size_t nFunctions = bIs121 ? _countof(functions121) : _countof(functions113);
		for (size_t i = 0; i < nFunctions; i++) {
			if (memcmp((const void*)functions[i].dwAddress, functions[i].code, sizeof(functions[i].code)) != 0) {
				return false;
			}
		}
		for (DWORD dwCall : a.dwHitEffectCalls) {
			if (!IsCallTo(dwCall, a.dwMobLoadLayer)) {
				return false;
			}
		}
		for (size_t i = 0; i < a.nFogCalls; i++) {
			if (!IsCallTo(a.dwFogCalls[i], a.dwMakeFog)) {
				return false;
			}
		}
		for (size_t i = 0; i < a.nSmokeCalls; i++) {
			if (!IsCallTo(a.dwSmokeCalls[i], a.dwMakeSmoke)) {
				return false;
			}
		}
		return true;
	}
}

namespace SkillEffect {
	bool Hook() {
		if (!CheckClient()) {
			DEBUG(L"Unable to match the skill effect functions of the client");
			return false;
		}
		const SkillAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		gGr2D = reinterpret_cast<void**>(a.dwGr2D);
		gConfig = reinterpret_cast<void**>(a.dwConfig);
		gUserLocal = reinterpret_cast<void**>(a.dwUserLocal);
		SADDR(&_LoadLayer, a.dwLoadLayer);
		SADDR(&_LoadLayerPath, a.dwLoadLayerPath);
		SADDR(&_CUser__LoadLayer, a.dwCUserLoadLayer);
		if (bIs121) {
			SADDR(&_CMob__LoadLayer121, a.dwMobLoadLayer);
		}
		else {
			SADDR(&_CMob__LoadLayer113, a.dwMobLoadLayer);
		}
		SADDR(&_RegisterFalling, a.dwRegisterFalling);
		SADDR(&_RegisterExplosion, a.dwRegisterExplosion);
		SADDR(&_RegisterFootHold, a.dwRegisterFootHold);
		SADDR(&_CMob__AddDamageInfo, a.dwMobAddDamageInfo);
		SADDR(&_HitEffect__AddTail, a.dwHitEffectAddTail);
		SADDR(&_CUserPool__OnUserRemotePacket, a.dwOnUserRemotePacket);
		SADDR(&_CUserPool__OnUserEnterField, a.dwOnUserEnterField);
		SADDR(&_CUserRemote__Update, a.dwUserRemoteUpdate);
		SADDR(&_CUser__OnSummonedPacket, a.dwOnSummonedPacket);
		bool ok = SHOOK(true, &_LoadLayer, LoadLayer_Hook) &&
			SHOOK(true, &_LoadLayerPath, LoadLayerPath_Hook) &&
			SHOOK(true, &_CUser__LoadLayer, CUser__LoadLayer_Hook) &&
			(bIs121 ? SHOOK(true, &_CMob__LoadLayer121, CMob__LoadLayer_Hook121) : SHOOK(true, &_CMob__LoadLayer113, CMob__LoadLayer_Hook113)) &&
			SHOOK(true, &_RegisterFalling, RegisterFalling_Hook) &&
			SHOOK(true, &_RegisterExplosion, RegisterExplosion_Hook) &&
			SHOOK(true, &_RegisterFootHold, RegisterFootHold_Hook) &&
			HookAnimation<kBullet>() &&
			HookAnimation<kFalling>() &&
			HookAnimation<kExplosion>() &&
			HookAnimation<kChainLightning>() &&
			SHOOK(true, &_CMob__AddDamageInfo, CMob__AddDamageInfo_Hook) &&
			SHOOK(true, &_HitEffect__AddTail, HitEffect__AddTail_Hook) &&
			SHOOK(true, &_CUserPool__OnUserRemotePacket, CUserPool__OnUserRemotePacket_Hook) &&
			SHOOK(true, &_CUserPool__OnUserEnterField, CUserPool__OnUserEnterField_Hook) &&
			SHOOK(true, &_CUserRemote__Update, CUserRemote__Update_Hook) &&
			SHOOK(true, &_CUser__OnSummonedPacket, CUser__OnSummonedPacket_Hook);
		// In TMS121 both bullet kinds share the CBullet list and update, hooked above as kBullet
		if (!bIs121) {
			ok = ok && HookAnimation<kMagicBullet>();
		}
		for (DWORD dwCall : a.dwHitEffectCalls) {
			ok = ok && WriteCall(dwCall, bIs121 ? (void*)LoadHitEffect121 : (void*)LoadHitEffect113);
		}
		pMakeFog = reinterpret_cast<MakeLayer_t>(a.dwMakeFog);
		pMakeSmoke = reinterpret_cast<MakeLayer_t>(a.dwMakeSmoke);
		for (size_t i = 0; i < a.nFogCalls; i++) {
			ok = ok && WriteCall(a.dwFogCalls[i], MakeFog_Hook);
		}
		for (size_t i = 0; i < a.nSmokeCalls; i++) {
			ok = ok && WriteCall(a.dwSmokeCalls[i], MakeSmoke_Hook);
		}
		return ok;
	}

	int GetOpacity(Owner owner) {
		Load();
		return nOpacity[owner];
	}

	void SetOpacity(Owner owner, int percent) {
		Load();
		nOpacity[owner] = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	}

	void Save() {
		for (int i = 0; i < kOwnerCount; i++) {
			if (!Preference::Save(kPreferenceNames[i], nOpacity[i])) {
				DEBUG(L"Unable to save the skill effect opacity");
			}
		}
	}
}
