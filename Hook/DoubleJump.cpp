#include "pch.h"
#include "DoubleJump.h"

#include "Resources/ClientVersion.h"

namespace {
	// Hermit and night walker, the only flash jumps of this client
	const DWORD kFlashJumps[] = { 4111006, 14101004 };

	// The singletons, field offsets and function addresses differ per version; the code below is shared
	struct DoubleJumpAddresses {
		DWORD dwUserLocal;
		DWORD dwContext;
		DWORD dwSkillInfo;
		DWORD dwInputSystem;
		size_t nMorphOffset; // CUserLocal
		size_t nRidingOffset;
		size_t nVecCtrlOffset;
		size_t nFlashJumpedOffset; // Set by flash jump, cleared on a foothold, ladder or rope
		size_t nVecCtrlInterfaceOffset; // CVecCtrl
		size_t nSpeedYOffset; // Scrambled, with its checksum behind it
		size_t nSpeedYChecksumOffset;
		size_t nFootholdOffset;
		size_t nCharacterDataOffset; // CWvsContext
		// CInputSystem, for each source of keys: the DirectInput device, whether it is in use, and the last pressed key or button.
		// The last one is negative until the client starts to repeat it. The client never initializes it without a device,
		// so it holds whatever was in the memory before
		size_t nKeyboardDeviceOffset;
		size_t nKeyboardActiveOffset;
		size_t nLastKeyOffset;
		size_t nJoystickDeviceOffset;
		size_t nJoystickActiveOffset;
		size_t nLastButtonOffset;
		DWORD dwJump;
		DWORD dwJumpKeyCall;
		DWORD dwJumpButtonCall;
		DWORD dwTranslateMessage;
		DWORD dwTranslateMessageCall;
		DWORD dwDoActiveSkill;
		DWORD dwGetSkillLevel;
		DWORD dwIsSwimming;
		DWORD dwIsOnRope;
		DWORD dwIsOnLadder;
		DWORD dwIsFalling;
		DWORD dwIsFallingCall;
		DWORD dwWriteSpeed;
		DWORD dwCVecCtrlJump;
		DWORD dwMoveAction;
		DWORD dwInit;
	};
	const DoubleJumpAddresses kAddresses113 = {
		0x00BF16E8, 0x00BED280, 0x00BED244, 0x00BF1AAC,
		0x350, 0x36C, 0xF00, 0x2814, 0xC, 0x68, 0x78, 0x110, 0x2084, 0x8, 0x20, 0x928, 0x10, 0x9D0, 0x9F0,
		0x00965F0F, 0x00968E62, 0x0097FF97, 0x00A0327E, 0x00A1ABA4,
		0x009863AF, 0x0076B36D, 0x0070882C, 0x00709476, 0x007094B0,
		0x0098BC15, 0x0098B9FD, 0x009D3734, 0x009D0F16, 0x00969B19, 0x009638AB,
	};
	const DoubleJumpAddresses kAddresses121 = {
		0x00DA4014, 0x00D9FB50, 0x00D9FB58, 0x00DA4410,
		0x3E0, 0x400, 0x1700, 0x370C, 0xC, 0x68, 0x78, 0x1A0, 0x209C, 0x8, 0x20, 0x928, 0x10, 0x9E0, 0xA00,
		0x00AAD78A, 0x00AB247A, 0x00AD270B, 0x00B743E0, 0x00B8FCA0,
		0x00AD933A, 0x00828817, 0x007ADB6E, 0x007292ED, 0x007292B3,
		0x00AE0B95, 0x00AE0FD7, 0x00695170, 0x00B3452F, 0x00AB3554, 0x00AAACE5,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const DoubleJumpAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kAddresses121 : kAddresses113;
	}
	bool IsV121() {
		return ClientVersion::Get() == ClientVersion::Id::V121;
	}

	void*& Global(DWORD dwAddress) {
		return *reinterpret_cast<void**>(dwAddress);
	}

	const size_t kIsUserFlyingIndex = 2; // Virtual function
	typedef int(__thiscall* CheckVecCtrl)(void* ecx);

	// All set in Hook() from Addresses()
	static void(__thiscall* CUserLocal__Jump)(void* ecx, int bEnforced) = nullptr;
	static int(__thiscall* CWndMan__TranslateMessage)(void* ecx, UINT* msg, WPARAM* wParam, LPARAM* lParam, LRESULT* plResult) = nullptr;
	static int(__thiscall* CUserLocal__DoActiveSkill)(void* ecx, DWORD dwSkillId, DWORD dwScanCode, int* pnConsumeCheck) = nullptr;
	static int(__thiscall* CSkillInfo__GetSkillLevel)(void* ecx, void* pCharacter, DWORD dwSkillId, void** ppSkill) = nullptr;
	static CheckVecCtrl CVecCtrl__IsSwimming = nullptr;
	static CheckVecCtrl CVecCtrl__IsOnRope = nullptr;
	static CheckVecCtrl CVecCtrl__IsOnLadder = nullptr;
	static CheckVecCtrl CVecCtrl__IsFalling = nullptr;
	static DWORD(__thiscall* WriteSpeed)(void* ecx, double value) = nullptr;

	// The player is in the air because of a jump and hasn't used flash jump since
	static bool bJumped = false;
	// Flash jump is used by the jump key right now
	static bool bFlashJumping = false;
	// The window message that is handled right now repeats a held key
	static bool bMessageRepeated = false;

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	void* GetVecCtrl(void* pUser) {
		const DoubleJumpAddresses& a = Addresses();
		BYTE* pInterface = Field<BYTE*>(pUser, a.nVecCtrlOffset);
		return pInterface == nullptr ? nullptr : pInterface - a.nVecCtrlInterfaceOffset;
	}

	bool IsAttached(void* pVecCtrl) {
		return Field<void*>(pVecCtrl, Addresses().nFootholdOffset) != nullptr || CVecCtrl__IsOnRope(pVecCtrl) || CVecCtrl__IsOnLadder(pVecCtrl);
	}

	// Jumping there is a stroke that can be repeated
	bool IsFloating(void* pVecCtrl) {
		return CVecCtrl__IsSwimming(pVecCtrl) || Field<CheckVecCtrl*>(pVecCtrl, 0)[kIsUserFlyingIndex](pVecCtrl);
	}

	DWORD GetFlashJump() {
		const DoubleJumpAddresses& a = Addresses();
		void* pContext = Global(a.dwContext);
		void* pCharacter = pContext == nullptr ? nullptr : Field<void*>(pContext, a.nCharacterDataOffset);
		void* pSkillInfo = Global(a.dwSkillInfo);
		if (pCharacter == nullptr || pSkillInfo == nullptr) {
			return 0;
		}
		for (DWORD dwSkillId : kFlashJumps) {
			if (CSkillInfo__GetSkillLevel(pSkillInfo, pCharacter, dwSkillId, nullptr) > 0) {
				return dwSkillId;
			}
		}
		return 0;
	}

	// Returns false if the key is an ordinary jump
	bool TryFlashJump(void* pUser) {
		const DoubleJumpAddresses& a = Addresses();
		void* pVecCtrl = GetVecCtrl(pUser);
		if (pVecCtrl == nullptr || IsAttached(pVecCtrl) || IsFloating(pVecCtrl)) {
			return false;
		}
		// The client refuses skills on a mount or while morphed with a message, which must not appear for a jump
		if (!bJumped || Field<int>(pUser, a.nRidingOffset) != 0 || Field<int>(pUser, a.nMorphOffset) != 0 || Field<int>(pUser, a.nFlashJumpedOffset) != 0) {
			return false;
		}
		const DWORD dwSkillId = GetFlashJump();
		if (dwSkillId == 0) {
			return false;
		}
		const bool bFalling = CVecCtrl__IsFalling(pVecCtrl) != 0;
		// The same as pressing the key of the skill, so the client checks MP and status by itself
		bFlashJumping = true;
		CUserLocal__DoActiveSkill(pUser, dwSkillId, 0, nullptr);
		bFlashJumping = false;
		if (Field<int>(pUser, a.nFlashJumpedOffset) == 0) {
			return true;
		}
		bJumped = false;
		// The skill only adds its speed in the next update, which would hardly stop a fall
		if (bFalling) {
			Field<DWORD>(pVecCtrl, a.nSpeedYChecksumOffset) = WriteSpeed((BYTE*)pVecCtrl + a.nSpeedYOffset, 0);
		}
		return true;
	}

	// The client only allows flash jump while rising, which is less than 0.3 seconds: too short for pressing a key twice
	int __fastcall IsFalling_Hook(void* ecx, void* edx) {
		return bFlashJumping ? 0 : CVecCtrl__IsFalling(ecx);
	}

	// Without a DirectInput keyboard or while a text box has the focus, keys are window messages.
	// The client removes the flag of a repeated key before it passes them on
	int __fastcall TranslateMessage_Hook(void* ecx, void* edx, UINT* msg, WPARAM* wParam, LPARAM* lParam, LRESULT* plResult) {
		const bool bPrevious = bMessageRepeated;
		bMessageRepeated = (*msg == WM_KEYDOWN || *msg == WM_SYSKEYDOWN) && (*lParam & (KF_REPEAT << 16)) != 0;
		const int result = CWndMan__TranslateMessage(ecx, msg, wParam, lParam, plResult);
		bMessageRepeated = bPrevious;
		return result;
	}

	struct InputSource {
		size_t nDeviceOffset;
		size_t nActiveOffset;
		size_t nLastPressedOffset;
	};

	// The client checks the same before it repeats a key (GenerateAutoKeyDown, the joystick auto-repeat)
	bool IsDeviceRepeated(const InputSource& source) {
		void* pInputSystem = Global(Addresses().dwInputSystem);
		return pInputSystem != nullptr && Field<void*>(pInputSystem, source.nDeviceOffset) != nullptr &&
			Field<int>(pInputSystem, source.nActiveOffset) != 0 && Field<int>(pInputSystem, source.nLastPressedOffset) > 0;
	}

	// Holding the key repeats it, which must not use the skill
	void JumpKey(void* pUser, int bEnforced, const InputSource& source) {
		const bool bRepeated = IsDeviceRepeated(source) || bMessageRepeated;
		if (bRepeated || !TryFlashJump(pUser)) {
			CUserLocal__Jump(pUser, bEnforced);
		}
	}

	void __fastcall JumpKey_Hook(void* ecx, void* edx, int bEnforced) {
		const DoubleJumpAddresses& a = Addresses();
		JumpKey(ecx, bEnforced, { a.nKeyboardDeviceOffset, a.nKeyboardActiveOffset, a.nLastKeyOffset });
	}

	void __fastcall JumpButton_Hook(void* ecx, void* edx, int bEnforced) {
		const DoubleJumpAddresses& a = Addresses();
		JumpKey(ecx, bEnforced, { a.nJoystickDeviceOffset, a.nJoystickActiveOffset, a.nLastButtonOffset });
	}

	// TMS113 void __thiscall CVecCtrl::Jump(CVecCtrl *this), also used by monsters and summons
	static void(__thiscall* _CVecCtrl__Jump)(void* ecx) = nullptr;
	void __fastcall CVecCtrl__Jump_Hook(void* ecx, void* edx) {
		void* pUserLocal = Global(Addresses().dwUserLocal);
		const bool bAttached = pUserLocal != nullptr && GetVecCtrl(pUserLocal) == ecx && IsAttached(ecx);
		_CVecCtrl__Jump(ecx);
		if (bAttached && !IsAttached(ecx)) {
			bJumped = true;
		}
	}

	// TMS113 int __thiscall CUserLocal::MoveAction(IVecCtrlOwner *this, int nInputX, int nInputY, int nMoveAction, CVecCtrl *pVecCtrl)
	// TMS121 names the same override OnResolveMoveAction.
	// The client clears its own flash jump flag here too, in every update on a foothold, ladder or rope
	static int(__thiscall* _CUserLocal__MoveAction)(void* ecx, int nInputX, int nInputY, int nMoveAction, void* pVecCtrl) = nullptr;
	int __fastcall CUserLocal__MoveAction_Hook(void* ecx, void* edx, int nInputX, int nInputY, int nMoveAction, void* pVecCtrl) {
		if (bJumped && pVecCtrl != nullptr && IsAttached(pVecCtrl)) {
			bJumped = false;
		}
		return _CUserLocal__MoveAction(ecx, nInputX, nInputY, nMoveAction, pVecCtrl);
	}

	// TMS113 void __thiscall CUserLocal::Init(CUserLocal *this)
	// Every map creates the player again. They may appear in the air, so a jump on the old map must not count
	static void(__thiscall* _CUserLocal__Init)(void* ecx) = nullptr;
	void __fastcall CUserLocal__Init_Hook(void* ecx, void* edx) {
		bJumped = false;
		_CUserLocal__Init(ecx);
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

	struct FunctionCheck {
		DWORD dwAddress;
		BYTE code[5];
	};
	const FunctionCheck kFunctions113[] = {
		{ 0x009D0F16, { 0x56, 0x8B, 0xF1, 0x83, 0xA6 } }, // CVecCtrl::Jump
		{ 0x00969B19, { 0xB8, 0x80, 0x34, 0xB0, 0x00 } }, // CUserLocal::MoveAction
		{ 0x009638AB, { 0xB8, 0xF5, 0x2F, 0xB0, 0x00 } }, // CUserLocal::Init
		{ 0x00965F0F, { 0x55, 0x8B, 0xEC, 0x51, 0x83 } }, // CUserLocal::Jump
		{ 0x009863AF, { 0xB8, 0xC4, 0x47, 0xB0, 0x00 } }, // CUserLocal::DoActiveSkill
		{ 0x0076B36D, { 0x55, 0x8B, 0xEC, 0x51, 0x8B } }, // CSkillInfo::GetSkillLevel
		{ 0x0070882C, { 0x55, 0x8B, 0xEC, 0x51, 0x51 } }, // CVecCtrl::IsSwimming
		{ 0x00709476, { 0x56, 0x57, 0xFF, 0xB1, 0x2C } }, // CVecCtrl::IsOnRope
		{ 0x007094B0, { 0x56, 0x57, 0xFF, 0xB1, 0x2C } }, // CVecCtrl::IsOnLadder
		{ 0x0098BC15, { 0x83, 0xB9, 0x10, 0x01, 0x00 } }, // CVecCtrl::IsFalling
		{ 0x009D3734, { 0x55, 0x8B, 0xEC, 0x83, 0xEC } }, // _ZtlSecureTear<double>
	};
	const FunctionCheck kFunctions121[] = {
		{ 0x00B3452F, { 0x56, 0x8B, 0xF1, 0x83, 0xA6 } }, // CVecCtrl::Jump
		{ 0x00AB3554, { 0xB8, 0xFC, 0x5E, 0xC9, 0x00 } }, // CUserLocal::OnResolveMoveAction
		{ 0x00AAACE5, { 0xB8, 0x99, 0x59, 0xC9, 0x00 } }, // CUserLocal::Init
		{ 0x00AAD78A, { 0x55, 0x8B, 0xEC, 0x51, 0x83 } }, // CUserLocal::Jump
		{ 0x00AD933A, { 0xB8, 0x9C, 0x76, 0xC9, 0x00 } }, // CUserLocal::DoActiveSkill
		{ 0x00828817, { 0x55, 0x8B, 0xEC, 0x51, 0x51 } }, // CSkillInfo::GetSkillLevel
		{ 0x007ADB6E, { 0x55, 0x8B, 0xEC, 0x51, 0x51 } }, // CVecCtrl::IsSwimming
		{ 0x007292ED, { 0x56, 0x57, 0xFF, 0xB1, 0xBC } }, // CVecCtrl::IsOnRope
		{ 0x007292B3, { 0x56, 0x57, 0xFF, 0xB1, 0xBC } }, // CVecCtrl::IsOnLadder
		{ 0x00AE0B95, { 0x83, 0xB9, 0xA0, 0x01, 0x00 } }, // CVecCtrl::IsFalling
		{ 0x00695170, { 0x55, 0x8B, 0xEC, 0x83, 0xEC } }, // _ZtlSecureTear<double>
	};

	// Nothing is changed unless every function is where it should be
	bool CheckClient() {
		const DoubleJumpAddresses& a = Addresses();
		const FunctionCheck* functions = IsV121() ? kFunctions121 : kFunctions113;
		const size_t nFunctions = IsV121() ? _countof(kFunctions121) : _countof(kFunctions113);
		for (size_t i = 0; i < nFunctions; i++) {
			if (memcmp((const void*)functions[i].dwAddress, functions[i].code, sizeof(functions[i].code)) != 0) {
				return false;
			}
		}
		return IsCallTo(a.dwJumpKeyCall, a.dwJump) &&
			IsCallTo(a.dwJumpButtonCall, a.dwJump) &&
			IsCallTo(a.dwIsFallingCall, a.dwIsFalling) &&
			IsCallTo(a.dwTranslateMessageCall, a.dwTranslateMessage);
	}
}

namespace DoubleJump {
	bool Hook() {
		const DoubleJumpAddresses& a = Addresses();
		if (!CheckClient()) {
			DEBUG(L"Unable to match the jump functions of the client");
			return false;
		}
		CUserLocal__Jump = reinterpret_cast<void(__thiscall*)(void*, int)>(a.dwJump);
		CWndMan__TranslateMessage = reinterpret_cast<int(__thiscall*)(void*, UINT*, WPARAM*, LPARAM*, LRESULT*)>(a.dwTranslateMessage);
		CUserLocal__DoActiveSkill = reinterpret_cast<int(__thiscall*)(void*, DWORD, DWORD, int*)>(a.dwDoActiveSkill);
		CSkillInfo__GetSkillLevel = reinterpret_cast<int(__thiscall*)(void*, void*, DWORD, void**)>(a.dwGetSkillLevel);
		CVecCtrl__IsSwimming = reinterpret_cast<CheckVecCtrl>(a.dwIsSwimming);
		CVecCtrl__IsOnRope = reinterpret_cast<CheckVecCtrl>(a.dwIsOnRope);
		CVecCtrl__IsOnLadder = reinterpret_cast<CheckVecCtrl>(a.dwIsOnLadder);
		CVecCtrl__IsFalling = reinterpret_cast<CheckVecCtrl>(a.dwIsFalling);
		WriteSpeed = reinterpret_cast<DWORD(__thiscall*)(void*, double)>(a.dwWriteSpeed);
		SADDR(&_CVecCtrl__Jump, a.dwCVecCtrlJump);
		SADDR(&_CUserLocal__MoveAction, a.dwMoveAction);
		SADDR(&_CUserLocal__Init, a.dwInit);
		bool ok = SHOOK(true, &_CVecCtrl__Jump, CVecCtrl__Jump_Hook) &&
			SHOOK(true, &_CUserLocal__MoveAction, CUserLocal__MoveAction_Hook) &&
			SHOOK(true, &_CUserLocal__Init, CUserLocal__Init_Hook) &&
			WriteCall(a.dwIsFallingCall, IsFalling_Hook) &&
			WriteCall(a.dwTranslateMessageCall, TranslateMessage_Hook) &&
			WriteCall(a.dwJumpKeyCall, JumpKey_Hook) &&
			WriteCall(a.dwJumpButtonCall, JumpButton_Hook);
		return ok;
	}
}
