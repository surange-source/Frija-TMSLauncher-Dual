#include "pch.h"
#include "QuickSlot.h"
#include "Resolution.h"

#include "Resources/ClientVersion.h"

namespace {
	// The status bar is 800 pixels wide and centered, the quick slots need 149 more on the right side
	const int kDockMinWidth = 1280;

	// The singletons, field offsets and function addresses differ per version; the code below is shared
	struct QuickSlotAddresses {
		DWORD dwConfig;
		DWORD dwScreenMsg;
		size_t nConfigShownOffset; // CConfig
		size_t nLayerOffset; // CUIStatusBar, background and icons; the layers of the labels hang on it
		size_t nBoxLayerOffset;
		size_t nBlinkLayerOffset;
		size_t nShownOffset;
		DWORD dwSlots; // int[8][2], the position of the slots in the art
		size_t nButtonOffsets[5]; // Equip, inventory, stats, skill and keyboard
		size_t nToggleButtonOffset;
		DWORD dwGetShortCutIndexByPos;
		DWORD dwHitTest;
		DWORD dwToggleQuickSlot;
		DWORD dwBlinkX; // The immediate of the add of the button x in the blink function
		DWORD dwMessageOffsets[2]; // The immediate byte of the and in CUIScreenMsg::AdjustPosition and MoveUp
		DWORD dwGetCanvas;
		DWORD dwInvalidateRect;
		DWORD dwScreenMsgAdjustPosition;
	};
	const QuickSlotAddresses kAddresses113 = {
		0x00BF16EC, 0x00BF3310, 0x58,
		0x924, 0x930, 0x93C, 0x970, 0x00BE62D0,
		{ 0x754, 0x75C, 0x764, 0x76C, 0x73C }, 0x744,
		0x008EF738, 0x008EF63D, 0x008F01F9, 0x008F0D0E, { 0x008B13D9, 0x008B1536 },
		0x00427ABF, 0x009FC3E8, 0x008B13B0,
	};
	const QuickSlotAddresses kAddresses121 = {
		0x00DA4018, 0x00DA6C40, 0x5C,
		0x14E0, 0x14EC, 0x14F8, 0x152C, 0x00D988E8,
		{ 0x12E4, 0x12EC, 0x12F4, 0x12FC, 0x12CC }, 0x12D4,
		0x00A20E62, 0x00A20D4E, 0x00A219C3, 0x00A22870, { 0x009D3D6A, 0x009D3EC7 },
		0x0042B7E6, 0x00B6BBD7, 0x009D3D41,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const QuickSlotAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kAddresses121 : kAddresses113;
	}
	bool IsV121() {
		return ClientVersion::Get() == ClientVersion::Id::V121;
	}

	void*& Global(DWORD dwAddress) {
		return *reinterpret_cast<void**>(dwAddress);
	}

	const int(&Slots())[8][2] {
		return *reinterpret_cast<const int(*)[8][2]>(Addresses().dwSlots);
	}

	const size_t kBlinkCount = 4;
	const int kKeyCount = 8;

	// Two coordinates are used. Layers start at the 800x600 block of the status bar, everything else
	// at its window, which is 22 pixels lower
	const int kWindowTop = 22;
	const int kBarWidth = 800;
	const int kBarHeight = 578; // Of the window

	// The art is 151x80 with a shadow on every side. Its white frame is in column 2-148 and row 2-77. The art is never
	// changed: the frame touches the status bar and the bottom of the screen
	const int kFrameLeft = 2;
	const int kFrameRight = 149;
	const int kFrameTop = 2;
	const int kFrameBottom = 78;

	const int kLayerX = 0x287;
	const int kLayerY = 0x1C5;
	const int kHiddenLayerY = 0x215;
	const int kDockedX = kBarWidth - kFrameLeft;
	const int kDockedY = kBarHeight - kFrameBottom;

	const int kSlotSize = 32;

	// They move to the place of the button that hides the quick slots
	const int kButtonX = 0x26A;
	const int kButtonY = 0x203;
	const int kButtonSpacing = 30;
	const int kToggleButtonX = 0x300;
	// The client finds a hidden button too, and it would cover the keyboard button. Nothing reaches this position
	const int kRemovedY = -100;
	const size_t kCtrlPositionOffset = 0x18; // CCtrlWnd, the same in both versions

	// UI/StatusBar.img/base/box has two frames. The left one is for the memo icon. Nothing is ever drawn in the right one,
	// and the equip button doesn't cover it completely, even at its original place
	const int kBoxX = 0x251;
	const int kBoxY = 0x203;
	const int kEmptyFrameLeft = 22;
	const int kEmptyFrameWidth = 20;
	const int kEmptyFrameHeight = 19;
	const DWORD kClearColor = 0x00FFFFFF; // The only color that erases, the others are blended

	// and eax, -78, how much higher the messages at the lower right are because of the quick slots
	const signed char kMessageOffset = -78;
	const signed char kDockedMessageOffset = -9; // The same distance to the frame
	const size_t kRelMoveIndex = 0x90 / sizeof(void*); // IWzVector2D
	const size_t kDrawRectangleIndex = 0x8C / sizeof(void*); // IWzCanvas

	static bool bHooked = false;
	static bool bDocked = false;

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	bool WriteCode(DWORD address, const void* pCode, size_t size) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)address, size, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memcpy((void*)address, pCode, size);
		VirtualProtect((void*)address, size, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)address, size);
		return true;
	}

	void RelMove(void* pVector, int x, int y) {
		if (pVector == nullptr) {
			return;
		}
		VARIANT vMissing;
		vMissing.vt = VT_ERROR;
		vMissing.scode = DISP_E_PARAMNOTFOUND;
		typedef HRESULT(__stdcall* RelMove_t)(void* pThis, int x, int y, VARIANT vTime, VARIANT vType);
		(*(RelMove_t**)pVector)[kRelMoveIndex](pVector, x, y, vMissing, vMissing);
	}

	// IWzGr2DLayer::Getcanvas, adds a reference; set in Hook() from Addresses()
	static IUnknown** (__thiscall* IWzGr2DLayer__Getcanvas)(void* ecx, IUnknown** ppCanvas, const VARIANT* pIndex) = nullptr;

	void EraseEmptyFrame(void* pStatusBar) {
		void* pLayer = Field<void*>(pStatusBar, Addresses().nBoxLayerOffset);
		if (pLayer == nullptr) {
			return;
		}
		VARIANT vIndex;
		vIndex.vt = VT_I4;
		vIndex.lVal = 0;
		IUnknown* pCanvas = nullptr;
		IWzGr2DLayer__Getcanvas(pLayer, &pCanvas, &vIndex);
		if (pCanvas == nullptr) {
			return;
		}
		typedef HRESULT(__stdcall* DrawRectangle_t)(IUnknown* pThis, int x, int y, int w, int h, DWORD color);
		(*(DrawRectangle_t**)pCanvas)[kDrawRectangleIndex](pCanvas, kBoxX + kEmptyFrameLeft, kBoxY, kEmptyFrameWidth, kEmptyFrameHeight, kClearColor);
		pCanvas->Release();
	}

	// int __thiscall CUIStatusBar::GetShortCutIndexByPos(void *this, int x, int y), for tooltips and drag and drop.
	// The client computes it from the slot table at run time; it ignores ecx in both versions
	static int(__thiscall* _CUIStatusBar__GetShortCutIndexByPos)(void* ecx, int x, int y) = nullptr;
	int __fastcall CUIStatusBar__GetShortCutIndexByPos_Hook(void* ecx, void* edx, int x, int y) {
		if (!bDocked) {
			return _CUIStatusBar__GetShortCutIndexByPos(ecx, x, y);
		}
		for (int i = 0; i < kKeyCount; i++) {
			const int left = kDockedX + Slots()[i][0];
			const int top = kDockedY + Slots()[i][1];
			if (x >= left && x < left + kSlotSize && y >= top && y < top + kSlotSize) {
				return i;
			}
		}
		return -1;
	}

	// int __thiscall CUIStatusBar::HitTest(void *this, int x, int y, CCtrlWnd **ppCtrl), 2 is inside, 0 is outside.
	// The window is only 800 pixels wide. This is the only check before it gets the mouse
	static int(__thiscall* _CUIStatusBar__HitTest)(void* ecx, int x, int y, void** ppCtrl) = nullptr;
	int __fastcall CUIStatusBar__HitTest_Hook(void* ecx, void* edx, int x, int y, void** ppCtrl) {
		if (!bDocked) {
			return _CUIStatusBar__HitTest(ecx, x, y, ppCtrl);
		}
		// Hidden quick slots don't take the mouse at the old place
		int& bShown = Field<int>(ecx, Addresses().nShownOffset);
		const int bOldShown = bShown;
		bShown = FALSE;
		const int nResult = _CUIStatusBar__HitTest(ecx, x, y, ppCtrl);
		bShown = bOldShown;
		if (nResult == 0 && x >= kBarWidth && x < kDockedX + kFrameRight && y >= kDockedY + kFrameTop && y < kBarHeight) {
			return 2;
		}
		return nResult;
	}

	// void __thiscall CUIStatusBar::ToggleQuickSlot(void *this), by the button or its key
	static void(__thiscall* _CUIStatusBar__ToggleQuickSlot)(void* ecx) = nullptr;
	void __fastcall CUIStatusBar__ToggleQuickSlot_Hook(void* ecx, void* edx) {
		if (!bDocked) {
			_CUIStatusBar__ToggleQuickSlot(ecx);
		}
	}

	void MoveButton(void* pStatusBar, size_t offset, int x, int y) {
		void* pButton = Field<void*>(pStatusBar, offset);
		if (pButton != nullptr) {
			RelMove(Field<void*>(pButton, kCtrlPositionOffset), x, y);
		}
	}

	// Every address that is patched, so another client version is never changed
	bool CheckCode() {
		struct Code {
			DWORD address;
			BYTE bytes[6];
		};
		const Code kCodes113[] = {
			{ 0x008EF738, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10 } },
			{ 0x008EF63D, { 0x55, 0x8B, 0xEC, 0xA1, 0x4C, 0x19 } },
			{ 0x008F01F9, { 0xB8, 0x5E, 0x7D, 0xAF, 0x00, 0xE8 } },
			{ 0x008B13D5, { 0x1B, 0xC0, 0x83, 0xE0, 0xB2, 0x05 } },
			{ 0x008B1532, { 0x1B, 0xC0, 0x83, 0xE0, 0xB2, 0x05 } },
			{ 0x008F0D0C, { 0x81, 0xC7, 0x6A, 0x02, 0x00, 0x00 } },
		};
		const Code kCodes121[] = {
			{ 0x00A20E62, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10 } },
			{ 0x00A20D4E, { 0x55, 0x8B, 0xEC, 0xA1, 0x98, 0x42 } },
			{ 0x00A219C3, { 0xB8, 0x16, 0x8C, 0xC8, 0x00, 0xE8 } },
			{ 0x009D3D66, { 0x1B, 0xC0, 0x83, 0xE0, 0xB2, 0x05 } },
			{ 0x009D3EC3, { 0x1B, 0xC0, 0x83, 0xE0, 0xB2, 0x05 } },
			{ 0x00A2286E, { 0x81, 0xC7, 0x6A, 0x02, 0x00, 0x00 } },
		};
		const Code* codes = IsV121() ? kCodes121 : kCodes113;
		const size_t nCodes = IsV121() ? _countof(kCodes121) : _countof(kCodes113);
		for (size_t i = 0; i < nCodes; i++) {
			__try {
				if (memcmp((const void*)codes[i].address, codes[i].bytes, sizeof(codes[i].bytes)) != 0) {
					return false;
				}
			}
			__except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}
		return true;
	}
}

namespace QuickSlot {
	bool Hook() {
		const QuickSlotAddresses& a = Addresses();
		if (!CheckCode()) {
			DEBUG(L"Unable to match the quick slot code of the client");
			return false;
		}
		IWzGr2DLayer__Getcanvas = reinterpret_cast<IUnknown** (__thiscall*)(void*, IUnknown**, const VARIANT*)>(a.dwGetCanvas);
		SADDR(&_CUIStatusBar__GetShortCutIndexByPos, a.dwGetShortCutIndexByPos);
		SADDR(&_CUIStatusBar__HitTest, a.dwHitTest);
		SADDR(&_CUIStatusBar__ToggleQuickSlot, a.dwToggleQuickSlot);
		bHooked = SHOOK(true, &_CUIStatusBar__GetShortCutIndexByPos, CUIStatusBar__GetShortCutIndexByPos_Hook) &&
			SHOOK(true, &_CUIStatusBar__HitTest, CUIStatusBar__HitTest_Hook) &&
			SHOOK(true, &_CUIStatusBar__ToggleQuickSlot, CUIStatusBar__ToggleQuickSlot_Hook);
		return bHooked;
	}

	void AdjustPosition(void* pStatusBar) {
		if (!bHooked || pStatusBar == nullptr) {
			return;
		}
		const QuickSlotAddresses& a = Addresses();
		bDocked = Resolution::GetUiWidth() >= kDockMinWidth;

		// The client refuses to drop anything on hidden quick slots. The choice of the player stays in the config
		void* pConfig = Global(a.dwConfig);
		int& bShown = Field<int>(pStatusBar, a.nShownOffset);
		bShown = bDocked || pConfig == nullptr ? TRUE : Field<int>(pConfig, a.nConfigShownOffset);
		if (bDocked) {
			RelMove(Field<void*>(pStatusBar, a.nLayerOffset), kDockedX, kDockedY + kWindowTop);
		}
		else {
			RelMove(Field<void*>(pStatusBar, a.nLayerOffset), kLayerX, bShown ? kLayerY : kHiddenLayerY);
		}

		const int nButtonX = kButtonX + (bDocked ? kButtonSpacing : 0);
		for (size_t i = 0; i < _countof(a.nButtonOffsets); i++) {
			MoveButton(pStatusBar, a.nButtonOffsets[i], nButtonX + (int)i * kButtonSpacing, kButtonY);
		}
		MoveButton(pStatusBar, a.nToggleButtonOffset, kToggleButtonX, bDocked ? kRemovedY : kButtonY);
		EraseEmptyFrame(pStatusBar);
		// The animation on a button is a layer, for example when there are skill points left
		for (size_t i = 0; i < kBlinkCount; i++) {
			RelMove(Field<void*>(pStatusBar, a.nBlinkLayerOffset + i * sizeof(void*)), nButtonX + (int)i * kButtonSpacing, kButtonY);
		}
		WriteCode(a.dwBlinkX, &nButtonX, sizeof(nButtonX));

		auto CWnd__InvalidateRect = reinterpret_cast<void(__thiscall*)(void*, const RECT*)>(a.dwInvalidateRect);
		CWnd__InvalidateRect(pStatusBar, nullptr);

		const signed char nMessageOffset = bDocked ? kDockedMessageOffset : kMessageOffset;
		for (DWORD address : a.dwMessageOffsets) {
			WriteCode(address, &nMessageOffset, sizeof(nMessageOffset));
		}
		void* pScreenMsg = Global(a.dwScreenMsg);
		if (pScreenMsg != nullptr) {
			auto CUIScreenMsg__AdjustPosition = reinterpret_cast<void(__thiscall*)(void*)>(a.dwScreenMsgAdjustPosition);
			CUIScreenMsg__AdjustPosition(pScreenMsg);
		}
	}
}
