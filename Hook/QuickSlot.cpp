#include "pch.h"
#include "QuickSlot.h"
#include "Resolution.h"

#include <comdef.h>

#include "Resources/ClientVersion.h"
#include "Resources/Config.h"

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

	// LongQuickSlot, ported from ezorsia LongQuickSlot.patch and adapted to both clients: 26 slots
	// (13x2) instead of 8. The three fixed 8-slot arrays of the client cannot grow in place (other fields follow
	// them), so every reader and writer is pointed at the arrays below and every count of 8
	// becomes 26 (0x1A). Installed all-or-nothing in HookLong when the client code matches.
	const int kLongCount = 26;
	const int kLongWidth = 466; // UI/StatusBarNew.img/base/quickSlot in UI2.wz, 466x80
	// Default keys (DirectInput scan codes), row 1 then row 2:
	// Shift Ins Home PgUp A S D F G H J K L / Ctrl Del End PgDn Z X C V B N M , .
	static const int kDefaultKeys26[26] = {
		42, 82, 71, 73, 30, 31, 32, 33, 34, 35, 36, 37, 38,
		29, 83, 79, 81, 44, 45, 46, 47, 48, 49, 50, 51, 52,
	};
	static const int kDefaultKeys28[28] = { // the same list, padded to the patch table size
		42, 82, 71, 73, 30, 31, 32, 33, 34, 35, 36, 37, 38,
		29, 83, 79, 81, 44, 45, 46, 47, 48, 49, 50, 51, 52, 29, 29,
	};
	int gPtShortKeyPos[26][2]; // Array_ptShortKeyPos: slot positions in the wide art, filled in HookLong
	int gPtShortKeyPosFixed[26][2]; // Array_ptShortKeyPos_Fixed_Tooltips: the same x, y 0 / 33
	BYTE gArrayExpanded[312]; // Array_Expanded: the slot info cache (12 bytes per slot), filled in HookLong
	static const BYTE kExpandedTemplate[26][2] = {
		{ 4, 4 }, { 4, 0 }, { 4, 1 }, { 4, 2 }, { 4, 3 }, { 4, 5 }, { 4, 6 }, { 4, 7 }, { 4, 8 }, { 4, 10 },
		{ 4, 11 }, { 4, 12 }, { 4, 13 }, { 4, 14 }, { 4, 15 }, { 4, 16 }, { 4, 17 }, { 4, 23 }, { 4, 24 }, { 4, 25 },
		{ 4, 26 }, { 4, 27 }, { 5, 50 }, { 5, 51 }, { 5, 52 }, { 5, 53 },
	};
	BYTE gCooldownArray[124]; // cooldown_Array of the patch: the skill cooltime state, filled 0xFF in HookLong
	static bool bLongInstalled = false;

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

	bool WriteImm8(DWORD address, BYTE value) {
		return WriteCode(address, &value, sizeof(value));
	}

	bool WriteImm32(DWORD address, DWORD value) {
		return WriteCode(address, &value, sizeof(value));
	}

	// Every address patched for LongQuickSlot (TMS121), so another client is never changed
	bool CheckCodeLong121() {
		struct Code {
			DWORD address;
			BYTE bytes[8];
			size_t size;
		};
		const Code kCodes[] = {
			{ 0x007E0CD3, { 0x6A, 0x20 }, 2 },
			{ 0x007E0CD5, { 0xBF, 0x2C, 0x58, 0xD6, 0x00 }, 5 },
			{ 0x007E0CEF, { 0x6A, 0x20 }, 2 },
			{ 0x007E0CF1, { 0x8D, 0x46, 0x24 }, 3 },
			{ 0x007E0DED, { 0x6A, 0x20 }, 2 },
			{ 0x007E0DF2, { 0x68, 0x2C, 0x58, 0xD6, 0x00 }, 5 },
			{ 0x007E0D45, { 0x6A, 0x20 }, 2 },
			{ 0x007E0D68, { 0x6A, 0x20 }, 2 },
			{ 0x007E0D6E, { 0x8D, 0x46, 0x24 }, 3 },
			{ 0x007E0DA7, { 0x6A, 0x20 }, 2 },
			{ 0x007E0DC4, { 0x6A, 0x20 }, 2 },
			{ 0x007E0DC7, { 0x83, 0xC6, 0x24 }, 3 },
			{ 0x00B8A4FD, { 0x6A, 0x44, 0xB9, 0x80, 0x9B }, 5 },
			{ 0x009486D9, { 0x6A, 0x20 }, 2 },
			{ 0x009486DF, { 0x8D, 0x47, 0x24 }, 3 },
			{ 0x00948783, { 0x6A, 0x20 }, 2 },
			{ 0x00948789, { 0x8D, 0x47, 0x24 }, 3 },
			{ 0x009477C3, { 0x8D, 0x48, 0x24 }, 3 },
			{ 0x009477C6, { 0x6A, 0x20 }, 2 },
			{ 0x0094B890, { 0x6A, 0x20 }, 2 },
			{ 0x0094B893, { 0x83, 0xC0, 0x24 }, 3 },
			{ 0x00A1FDD6, { 0x8D, 0x86, 0x3C, 0x15, 0x00, 0x00 }, 6 },
			{ 0x00A1FDE9, { 0x83, 0xFA, 0x08 }, 3 },
			{ 0x00A1FDF6, { 0x6A, 0x60, 0x53, 0x50, 0xE8 }, 5 },
			{ 0x00A1FE42, { 0x8D, 0x9E, 0x3C, 0x15, 0x00, 0x00 }, 6 },
			{ 0x00A1FE4B, { 0xC7, 0x45, 0xE8, 0x08, 0x00, 0x00, 0x00 }, 7 },
			{ 0x00A1A1C8, { 0x8D, 0xB4, 0x83, 0x38, 0x15, 0x00, 0x00 }, 7 },
			{ 0x00406A03, { 0xB8, 0xFB, 0x25, 0xC2, 0x00, 0xE8 }, 6 },
			{ 0x00A13308, { 0x68, 0x97, 0x00, 0x00, 0x00 }, 5 },
			{ 0x00A135DA, { 0x68, 0x97, 0x00, 0x00, 0x00 }, 5 },
			{ 0x00A20502, { 0x05, 0x3C, 0x15, 0x00, 0x00 }, 5 },
			{ 0x00A20CCA, { 0x83, 0x7D, 0xC0, 0x24 }, 4 },
			{ 0x00A20ECE, { 0x83, 0xF8, 0x08 }, 3 },
			{ 0x00A20EDA, { 0x8B, 0x88, 0xE8, 0x88, 0xD9, 0x00 }, 6 },
			{ 0x00A20EE2, { 0x8B, 0x80, 0xEC, 0x88, 0xD9, 0x00 }, 6 },
			{ 0x00A20E81, { 0xBE, 0xEC, 0x88, 0xD9, 0x00 }, 5 },
			{ 0x00A20EB3, { 0x81, 0xFE, 0x2C, 0x89, 0xD9, 0x00 }, 6 },
			{ 0x00A22F37, { 0x8D, 0xB3, 0xE0, 0x15, 0x00, 0x00 }, 6 },
			{ 0x00A22F3D, { 0x8D, 0xBB, 0x3D, 0x15, 0x00, 0x00 }, 6 },
			{ 0x00A23239, { 0x83, 0x7D, 0xE4, 0x08 }, 4 },
			{ 0x00A23362, { 0x8D, 0xBB, 0x3C, 0x15, 0x00, 0x00 }, 6 },
			{ 0x00A2358F, { 0x83, 0x7D, 0xEC, 0x08 }, 4 },
			{ 0x00A23646, { 0x83, 0x7D, 0xEC, 0x08 }, 4 },
			{ 0x0053534D, { 0x83, 0xF8, 0x08 }, 3 },
			{ 0x005354C0, { 0x83, 0xFB, 0x08 }, 3 },
			{ 0x005355EC, { 0x83, 0x7D, 0xF8, 0x08 }, 4 },
		};
		for (size_t i = 0; i < _countof(kCodes); i++) {
			__try {
				if (memcmp((const void*)kCodes[i].address, kCodes[i].bytes, kCodes[i].size) != 0) {
					return false;
				}
			}
			__except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}
		return true;
	}

	// Every address patched for LongQuickSlot (TMS113), so another client is never changed
	bool CheckCodeLong113() {
		struct Code {
			DWORD address;
			BYTE bytes[8];
			size_t size;
		};
		const Code kCodes[] = {
			{ 0x005C0110, { 0x8B, 0x44, 0x24, 0x04, 0x83, 0xF8 }, 6 },
			{ 0x00406368, { 0xB8, 0x3B, 0xEE, 0xA9, 0x00, 0xE8 }, 6 },
			{ 0x008EE77B, { 0x8D, 0x86, 0x80, 0x09, 0x00, 0x00 }, 6 },
			{ 0x008EE78E, { 0x83, 0xFA, 0x08 }, 3 },
			{ 0x008EE79B, { 0x6A, 0x60, 0x53, 0x50, 0xE8 }, 5 },
			{ 0x008EE7D8, { 0x8D, 0x9E, 0x80, 0x09, 0x00, 0x00 }, 6 },
			{ 0x008EE9FC, { 0x83, 0x7D, 0xF0, 0x08 }, 4 },
			{ 0x008EEE2E, { 0x05, 0x80, 0x09, 0x00, 0x00 }, 5 },
			{ 0x008EF5C1, { 0x83, 0x7D, 0xC8, 0x08 }, 4 },
			{ 0x008E8C67, { 0x8D, 0xB4, 0x83, 0x7C, 0x09, 0x00, 0x00 }, 7 },
			{ 0x008EF7A4, { 0x83, 0xF8, 0x08 }, 3 },
			{ 0x008EF7B0, { 0x8B, 0x88, 0xD0, 0x62, 0xBE, 0x00 }, 6 },
			{ 0x008EF7B8, { 0x8B, 0x80, 0xD4, 0x62, 0xBE, 0x00 }, 6 },
			{ 0x008EF757, { 0xBE, 0xD4, 0x62, 0xBE, 0x00 }, 5 },
			{ 0x008EF789, { 0x81, 0xFE, 0x14, 0x63, 0xBE, 0x00 }, 6 },
			{ 0x008F13D5, { 0x8D, 0xB3, 0x24, 0x0A, 0x00, 0x00 }, 6 },
			{ 0x008F13DB, { 0x8D, 0xBB, 0x81, 0x09, 0x00, 0x00 }, 6 },
			{ 0x008F16D7, { 0x83, 0x7D, 0xE4, 0x08 }, 4 },
			{ 0x008EEF48, { 0x3B, 0xC3, 0xC6, 0x45, 0xFC, 0x24, 0x75, 0x0D }, 8 },
			{ 0x008EEE78, { 0xFF, 0x75, 0xC8, 0xC6, 0x45, 0xFC, 0x20 }, 7 },
			{ 0x00506378, { 0x83, 0xFB, 0x08 }, 3 },
			{ 0x00500BDE, { 0x83, 0xE6, 0xAF }, 3 },
			{ 0x008E23A5, { 0x68, 0x97, 0x00, 0x00, 0x00 }, 5 },
			{ 0x008E2677, { 0x68, 0x97, 0x00, 0x00, 0x00 }, 5 },
			{ 0x008E2909, { 0x68, 0x97, 0x00, 0x00, 0x00 }, 5 },
		};
		for (size_t i = 0; i < _countof(kCodes); i++) {
			__try {
				if (memcmp((const void*)kCodes[i].address, kCodes[i].bytes, kCodes[i].size) != 0) {
					return false;
				}
			}
			__except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}
		return true;
	}

	bool WriteJump(DWORD address, const BYTE* pCave) {
		BYTE code[5] = { 0xE9, 0, 0, 0, 0 };
		*(DWORD*)(code + 1) = (DWORD)pCave - (address + 5);
		return WriteCode(address, code, sizeof(code));
	}

	// CQuickslotKeyMappedMan::CreateInstance allocates 0x44 with a push imm8; 0xD4 does not fit
	bool InstallAllocCave() {
		BYTE* pCave = (BYTE*)VirtualAlloc(nullptr, 15, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
		if (pCave == nullptr) {
			return false;
		}
		BYTE code[15] = { 0x68, 0xD4, 0, 0, 0, 0xB9, 0x80, 0x9B, 0xDA, 0x00, 0xE9, 0, 0, 0, 0 };
		*(DWORD*)(code + 11) = 0x00B8A504 - ((DWORD)pCave + 15); // jmp to the Alloc call
		memcpy(pCave, code, sizeof(code));
		return WriteJump(0x00B8A4FD, pCave);
	}

	// CompareValidateFuncKeyMappedInfo memsets the cache with a push imm8 of 0x60; 0x138 does not fit.
	// dwReturn is the instruction after the memset call (add esp, 0Ch in both clients).
	bool InstallMemsetCave(DWORD dwSite, DWORD dwMemset, DWORD dwReturn) {
		BYTE* pCave = (BYTE*)VirtualAlloc(nullptr, 17, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
		if (pCave == nullptr) {
			return false;
		}
		BYTE code[17] = { 0x68, 0x38, 0x01, 0, 0, 0x53, 0x50, 0xE8, 0, 0, 0, 0, 0xE9, 0, 0, 0, 0 };
		*(DWORD*)(code + 8) = dwMemset - ((DWORD)pCave + 12); // call memset
		*(DWORD*)(code + 13) = dwReturn - ((DWORD)pCave + 17); // jmp to add esp, 0Ch
		memcpy(pCave, code, sizeof(code));
		return WriteJump(dwSite, pCave);
	}

	// CQuickSlot::Draw draws the per-slot key label (BtNPT/key/<slot>) without checking the canvas:
	// on TMS113 the art only has keys 0-7, so slots 8-25 would draw a null canvas and crash inside
	// CANVAS.DLL at the first Draw. The cave repeats the layer-null check and also skips the draw
	// (to the canvas cleanup at 0x8EEFA0) when the label canvas is null.
	bool InstallBtNptGuardCave() {
		BYTE* pCave = (BYTE*)VirtualAlloc(nullptr, 28, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
		if (pCave == nullptr) {
			return false;
		}
		BYTE code[28] = {
			0x3B, 0xC3,             // cmp eax, ebx
			0xC6, 0x45, 0xFC, 0x24, // mov byte ptr [ebp-4], 24h
			0x75, 0x05,             // jnz +5 (to the canvas check)
			0xE9, 0, 0, 0, 0,       // jmp to the _com_issue_error block
			0x83, 0x7D, 0xEC, 0x00, // cmp dword ptr [ebp-14h], 0 (the label canvas)
			0x0F, 0x84, 0, 0, 0, 0, // jz to the canvas cleanup
			0xE9, 0, 0, 0, 0,       // jmp back to the draw setup
		};
		*(DWORD*)(code + 9) = 0x008EEF50 - ((DWORD)pCave + 13); // jmp to the _com_issue_error block
		*(DWORD*)(code + 19) = 0x008EEFA0 - ((DWORD)pCave + 23); // jz to the canvas cleanup
		*(DWORD*)(code + 24) = 0x008EEF5D - ((DWORD)pCave + 28); // jmp back to the draw setup
		memcpy(pCave, code, sizeof(code));
		return WriteJump(0x008EEF48, pCave);
	}

	// CQuickSlot::Draw loads the key-label property once (StringPool 1950 =
	// UI/StatusBar.img/key, only keys 0-7) and then formats each slot's child name with string
	// 5377 ("%d", the slot index) and looks it up on that property. The label glyphs by keycode
	// that TMS121 reads exist on TMS113 in the mounted UI2.wz at
	// UIWindowNew.img/KeyConfig/quickslotConfig/key/<keycode> (68 entries, all 26 default keys).
	// The GetBSTR hook below redirects the property load to that node, and this cave changes the
	// Format argument from the slot index to kDefaultKeys26[slot] (slot keys are fixed on TMS113),
	// so the child lookup finds the glyph by keycode. The BtNpt guard above stays as the fallback
	// when a glyph is missing from the mounted UI2.wz.
	bool InstallKeyCodeArgCave() {
		BYTE* pCave = (BYTE*)VirtualAlloc(nullptr, 20, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
		if (pCave == nullptr) {
			return false;
		}
		BYTE code[20] = {
			0x8B, 0x55, 0xC8,             // mov edx, [ebp-38h] (slot)
			0x8B, 0x14, 0x95, 0, 0, 0, 0, // mov edx, [kDefaultKeys26+edx*4]
			0x52,                         // push edx (keycode, instead of the slot)
			0xC6, 0x45, 0xFC, 0x20,       // mov byte ptr [ebp-4], 20h (the overwritten instruction)
			0xE9, 0, 0, 0, 0,             // jmp back to the Format argument pushes
		};
		memcpy(pCave, code, sizeof(code));
		*(DWORD*)(pCave + 6) = (DWORD)kDefaultKeys26;
		*(DWORD*)(pCave + 16) = 0x008EEE7F - ((DWORD)pCave + 20); // jmp back
		return WriteJump(0x008EEE78, pCave);
	}

	// A 6-byte lea becomes a 5-byte mov plus a nop; the opcode loads the array address into the register
	bool RedirectLea(DWORD address, BYTE opcode, const void* target) {
		BYTE code[6] = { opcode, 0, 0, 0, 0, 0x90 };
		*(DWORD*)(code + 1) = (DWORD)target;
		return WriteCode(address, code, sizeof(code));
	}

	bool InstallLongPatches121() {
		const BYTE nSize = 0x68; // 26 * sizeof(int)
		const BYTE nOld = 0x6C; // 4 + 26*4, was 0x24
		const BYTE nCount = (BYTE)kLongCount; // 0x1A, was 8
		bool ok = true;
		// CQuickslotKeyMappedMan: ctor, DefaultQuickslotKeyMap, OnInit, SaveQuickslotKeyMap,
		// and the _Old accesses in CUIKeyConfig (OnDestroy, destructor, CNoticeDlg::OnChildNotify).
		// The alloc size grows in InstallAllocCave, the packet sizes grow with the copy sizes like
		// in the patch (the server only ever sees them through Save/OnInit).
		ok = WriteImm8(0x007E0CD4, nSize) && ok;
		ok = WriteImm32(0x007E0CD6, (DWORD)kDefaultKeys28) && ok;
		ok = WriteImm8(0x007E0CF0, nSize) && ok;
		ok = WriteImm8(0x007E0CF3, nOld) && ok;
		ok = WriteImm8(0x007E0DEE, nSize) && ok;
		ok = WriteImm32(0x007E0DF3, (DWORD)kDefaultKeys26) && ok;
		ok = WriteImm8(0x007E0D46, nSize) && ok;
		ok = WriteImm8(0x007E0D69, nSize) && ok;
		ok = WriteImm8(0x007E0D70, nOld) && ok;
		ok = WriteImm8(0x007E0DA8, nSize) && ok;
		ok = WriteImm8(0x007E0DC5, nSize) && ok;
		ok = WriteImm8(0x007E0DC9, nOld) && ok;
		ok = WriteImm8(0x009486DA, nSize) && ok;
		ok = WriteImm8(0x009486E1, nOld) && ok;
		ok = WriteImm8(0x00948784, nSize) && ok;
		ok = WriteImm8(0x0094878B, nOld) && ok;
		ok = WriteImm8(0x009477C5, nOld) && ok;
		ok = WriteImm8(0x009477C7, nSize) && ok;
		ok = WriteImm8(0x0094B891, nSize) && ok;
		ok = WriteImm8(0x0094B895, nOld) && ok;
		// CQuickSlot::CompareValidateFuncKeyMappedInfo: cache base twice, counts, memset cave
		ok = RedirectLea(0x00A1FDD6, 0xB8, gArrayExpanded) && ok;
		ok = WriteImm8(0x00A1FDEB, nCount) && ok;
		ok = RedirectLea(0x00A1FE42, 0xBB, gArrayExpanded) && ok;
		ok = WriteImm32(0x00A1FE4E, nCount) && ok;
		// CQuickSlot::Draw: cache base (add becomes mov, same length) and the key offset end
		{
			BYTE code[5] = { 0xB8, 0, 0, 0, 0 };
			*(DWORD*)(code + 1) = (DWORD)gArrayExpanded;
			ok = WriteCode(0x00A20502, code, sizeof(code)) && ok;
		}
		ok = WriteImm8(0x00A20CCD, 0x6C) && ok;
		// CUIStatusBar::OnMouseMove: lea esi, [ebx + eax*4 + 0x1538] becomes lea esi, [eax*4 + &gArrayExpanded - 4].
		// The absolute form needs mod=00 in the ModRM (0xB4 -> 0x34) as well as the SIB base=none;
		// with mod=10 the base field still means EBP and the tooltip reads stack garbage.
		ok = WriteImm8(0x00A1A1C9, 0x34) && ok;
		ok = WriteImm8(0x00A1A1CA, 0x85) && ok;
		ok = WriteImm32(0x00A1A1CB, (DWORD)gArrayExpanded - 4) && ok;
		// GetPosByIndex: bound and table pointers; GetShortCutIndexByPos: tooltip table and its end
		ok = WriteImm8(0x00A20ED0, nCount) && ok;
		ok = WriteImm32(0x00A20EDC, (DWORD)gPtShortKeyPos) && ok;
		ok = WriteImm32(0x00A20EE4, (DWORD)gPtShortKeyPos + 4) && ok;
		ok = WriteImm32(0x00A20E82, (DWORD)gPtShortKeyPosFixed + 4) && ok;
		ok = WriteImm32(0x00A20EB5, (DWORD)gPtShortKeyPosFixed + 4 + (DWORD)kLongCount * 8) && ok;
		// DrawSkillCooltime: state and info pointers, bound. DrawConsumeItemCooltime: same, two bounds.
		ok = RedirectLea(0x00A22F37, 0xBE, gCooldownArray) && ok;
		ok = RedirectLea(0x00A22F3D, 0xBF, (const BYTE*)gArrayExpanded + 1) && ok;
		ok = WriteImm8(0x00A2323C, nCount) && ok;
		ok = RedirectLea(0x00A23362, 0xBF, gArrayExpanded) && ok;
		ok = WriteImm8(0x00A23592, nCount) && ok;
		ok = WriteImm8(0x00A23649, nCount) && ok;
		// Drag and drop bounds
		ok = WriteImm8(0x0053534F, nCount) && ok;
		ok = WriteImm8(0x005354C2, nCount) && ok;
		ok = WriteImm8(0x005355EF, nCount) && ok;
		// Both quickslot layers are created 466 wide (the art and the labels use the full width)
		ok = WriteImm32(0x00A13309, kLongWidth) && ok;
		ok = WriteImm32(0x00A135DB, kLongWidth) && ok;
		ok = InstallAllocCave() && ok;
		ok = InstallMemsetCave(0x00A1FDF6, 0x00C0D2A0, 0x00A1FDFF) && ok;
		// The patch's Restore_Array_Expanded cave is not ported: CompareValidateFuncKeyMappedInfo
		// rebuilds all 26 entries from CFuncKeyMappedMan on every Draw, so the template leftovers
		// in gArrayExpanded are always overwritten before they are drawn.
		return ok;
	}

	// TMS113 has no CQuickslotKeyMappedMan: CFuncKeyMappedMan stores 89 FUNCKEY_MAPPED entries
	// indexed by keycode (current at +4, _Old at +449), and slot i reads entries[kDefaultKeys26[i]]
	// through sub_5C0110's hardcoded switch over the 8 default keycodes. Hooking that accessor
	// (GetFuncKeyMappedBySlot_Hook) extends the mapping to 26 slots, so no allocation or packet
	// sizes change on this version; the slot→keycode list is the same one as on TMS121.
	bool InstallLongPatches113() {
		const BYTE nCount = (BYTE)kLongCount; // 0x1A, was 8
		bool ok = true;
		// CQuickSlot::CompareValidateFuncKeyMappedInfo: cache base twice, counts, memset cave
		ok = RedirectLea(0x008EE77B, 0xB8, gArrayExpanded) && ok;
		ok = WriteImm8(0x008EE790, nCount) && ok;
		ok = RedirectLea(0x008EE7D8, 0xBB, gArrayExpanded) && ok;
		ok = WriteImm8(0x008EE9FF, nCount) && ok;
		// CQuickSlot::Draw: cache base (add eax, 980h becomes mov eax, &gArrayExpanded) and the loop bound
		{
			BYTE code[5] = { 0xB8, 0, 0, 0, 0 };
			*(DWORD*)(code + 1) = (DWORD)gArrayExpanded;
			ok = WriteCode(0x008EEE2E, code, sizeof(code)) && ok;
		}
		ok = WriteImm8(0x008EF5C4, nCount) && ok;
		// CUIStatusBar::OnMouseMove: lea esi, [ebx + eax*4 + 0x97C] becomes lea esi, [eax*4 + &gArrayExpanded - 4].
		// The absolute form needs mod=00 in the ModRM (0xB4 -> 0x34) as well as the SIB base=none.
		ok = WriteImm8(0x008E8C68, 0x34) && ok;
		ok = WriteImm8(0x008E8C69, 0x85) && ok;
		ok = WriteImm32(0x008E8C6A, (DWORD)gArrayExpanded - 4) && ok;
		// GetPosByIndex: bound and both table pointers; GetShortCutIndexByPos: tooltip table and its end
		ok = WriteImm8(0x008EF7A6, nCount) && ok;
		ok = WriteImm32(0x008EF7B2, (DWORD)gPtShortKeyPos) && ok;
		ok = WriteImm32(0x008EF7BA, (DWORD)gPtShortKeyPos + 4) && ok;
		ok = WriteImm32(0x008EF758, (DWORD)gPtShortKeyPosFixed + 4) && ok;
		ok = WriteImm32(0x008EF78B, (DWORD)gPtShortKeyPosFixed + 4 + (DWORD)kLongCount * 8) && ok;
		// DrawSkillCooltime: state and info pointers, bound (there is no separate consume-item
		// cooltime draw on TMS113; item icons are drawn by the main Draw loop above)
		ok = RedirectLea(0x008F13D5, 0xBE, gCooldownArray) && ok;
		ok = RedirectLea(0x008F13DB, 0xBF, (const BYTE*)gArrayExpanded + 1) && ok;
		ok = WriteImm8(0x008F16DA, nCount) && ok;
		// Drag and drop bounds: CDraggableSkill::MapFuncKey (cmp ebx, 8) and CDraggableItem::UnmapFuncKey.
		// The UnmapFuncKey bound is computed (and esi, 0xAF; add esi, 0x59) so that it is 8 in quickslot
		// mode and 89 in palette mode; imm8 0xC1 makes it 26 in quickslot mode (0x59 + sext(0xC1) = 26).
		// CDraggableItem::MapFuncKey and CDraggableMenu::MapFuncKey have no slot bound and work as-is.
		ok = WriteImm8(0x0050637A, nCount) && ok;
		ok = WriteImm8(0x00500BE0, 0xC1) && ok;
		// The bar, icon and cooltime layers are created 151 wide; all three are widened to 466
		// (on TMS113 the cooltime shade has its own layer at +0x9E0, unlike TMS121)
		ok = WriteImm32(0x008E23A6, kLongWidth) && ok;
		ok = WriteImm32(0x008E2678, kLongWidth) && ok;
		ok = WriteImm32(0x008E290A, kLongWidth) && ok;
		ok = InstallMemsetCave(0x008EE79B, 0x00A8ACC0, 0x008EE7A4) && ok;
		ok = InstallBtNptGuardCave() && ok;
		ok = InstallKeyCodeArgCave() && ok;
		return ok;
	}

	// CQuickSlot::Draw loads the background art through a StringPool index (0x7CD on TMS121,
	// 0x7DC on TMS113) every frame. On a wide screen that path is redirected to the wide art in
	// UI2.wz; the client's own load then realizes the 466-wide canvas and paints it onto the bar
	// layer (the layers are created 466 wide by the CreateLayer width patches).
	typedef void* (__thiscall* GetBSTR_t)(void* ecx, void* pResult, unsigned int nIdx);
	static GetBSTR_t _GetBSTR = nullptr;

	void* __fastcall GetBSTR_Hook(void* ecx, void* edx, void* pResult, unsigned int nIdx) {
		void* pRet = _GetBSTR(ecx, pResult, nIdx);
		// TMS113 only: the key-label property (index 1950, used only by CQuickSlot::Draw) is
		// redirected to the keycode-named glyphs in UI2.wz; see InstallKeyCodeArgCave above.
		if (!IsV121() && nIdx == 1950) {
			_bstr_t& r = *reinterpret_cast<_bstr_t*>(pResult);
			static bool bLoggedKey = false;
			if (!bLoggedKey) {
				bLoggedKey = true;
				DEBUG(L"LongQuickSlot key path was: " + std::wstring(r));
			}
			r = L"UI/UIWindowNew.img/KeyConfig/quickslotConfig/key";
			return pRet;
		}
		// The quickSlot path index differs per version (0x7CD on TMS121, 0x7DC on TMS113)
		const unsigned int nQuickSlotIdx = IsV121() ? 0x7CD : 0x7DC;
		if (nIdx == nQuickSlotIdx && Resolution::GetUiWidth() > 1280) {
			_bstr_t& r = *reinterpret_cast<_bstr_t*>(pResult);
			static bool bLogged = false;
			if (!bLogged) {
				bLogged = true;
				DEBUG(L"LongQuickSlot BSTR path was: " + std::wstring(r));
			}
			r = L"UI/StatusBarNew.img/base/quickSlot";
		}
		return pRet;
	}

	// CFuncKeyMappedMan::GetFuncKeyMappedBySlot (sub_5C0110 on TMS113): the client maps slot i to
	// entries[defaultKey[i]] with a hardcoded switch over the 8 default keycodes. The entries are
	// 5 bytes at man+4 indexed by keycode, so returning this+4+5*key for the 26 default keys
	// extends the mapping; out-of-range slots keep the original behavior.
	typedef void* (__thiscall* GetFuncKeyMappedBySlot_t)(void* ecx, int nSlot);
	static GetFuncKeyMappedBySlot_t _GetFuncKeyMappedBySlot = nullptr;

	void* __fastcall GetFuncKeyMappedBySlot_Hook(void* ecx, void* edx, int nSlot) {
		if (nSlot >= 0 && nSlot < kLongCount) {
			return (BYTE*)ecx + 4 + 5 * kDefaultKeys26[nSlot];
		}
		return _GetFuncKeyMappedBySlot(ecx, nSlot);
	}

	bool HookLong() {
		const bool bIs121 = IsV121();
		if (!(bIs121 ? CheckCodeLong121() : CheckCodeLong113())) {
			DEBUG(L"LongQuickSlot: client code does not match");
			return false;
		}
		for (int i = 0; i < kLongCount; i++) {
			gPtShortKeyPos[i][0] = 7 + 35 * (i % 13);
			gPtShortKeyPos[i][1] = i < 13 ? 8 : 41;
			gPtShortKeyPosFixed[i][0] = gPtShortKeyPos[i][0];
			gPtShortKeyPosFixed[i][1] = i < 13 ? 0 : 33;
			gArrayExpanded[i * 12] = kExpandedTemplate[i][0];
			gArrayExpanded[i * 12 + 1] = kExpandedTemplate[i][1];
		}
		memset(gCooldownArray, 0xFF, sizeof(gCooldownArray));
		if (!(bIs121 ? InstallLongPatches121() : InstallLongPatches113())) {
			DEBUG(L"LongQuickSlot: unable to patch the client");
			return false;
		}
		SADDR(&_GetBSTR, bIs121 ? 0x00406A03 : 0x00406368);
		bool bOk = SHOOK(true, &_GetBSTR, GetBSTR_Hook);
		if (!bIs121 && bOk) {
			SADDR(&_GetFuncKeyMappedBySlot, 0x005C0110);
			bOk = SHOOK(true, &_GetFuncKeyMappedBySlot, GetFuncKeyMappedBySlot_Hook);
		}
		DEBUG(L"LongQuickSlot: installed=" + std::to_wstring((int)bOk));
		return bOk;
	}

	// int __thiscall CUIStatusBar::GetShortCutIndexByPos(void *this, int x, int y), for tooltips and drag and drop.
	// The client computes it from the slot table at run time; it ignores ecx in both versions
	static int(__thiscall* _CUIStatusBar__GetShortCutIndexByPos)(void* ecx, int x, int y) = nullptr;
	int __fastcall CUIStatusBar__GetShortCutIndexByPos_Hook(void* ecx, void* edx, int x, int y) {
		if (bLongInstalled && bDocked) {
			for (int i = 0; i < kLongCount; i++) {
				const int left = kDockedX + gPtShortKeyPos[i][0];
				const int top = kDockedY + gPtShortKeyPos[i][1];
				if (x >= left && x < left + kSlotSize && y >= top && y < top + kSlotSize) {
					return i;
				}
			}
			return -1;
		}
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
		const int nRight = kDockedX + (bLongInstalled ? kLongWidth : kFrameRight);
		if (nResult == 0 && x >= kBarWidth && x < nRight && y >= kDockedY + kFrameTop && y < kBarHeight) {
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
		if (bHooked && Config::IsLongQuickSlot) {
			bLongInstalled = HookLong();
			if (!bLongInstalled) {
				DEBUG(L"LongQuickSlot: not installed, keep 8 slots");
			}
		}
		else if (bHooked) {
			DEBUG(L"LongQuickSlot: disabled by config, keep 8 slots");
		}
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
