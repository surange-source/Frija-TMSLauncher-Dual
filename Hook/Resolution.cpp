#include "pch.h"
#include "Gr2D.h"
#include "QuickSlot.h"
#include "Resolution.h"

#include "Resources/ClientVersion.h"
#include "Resources/Config.h"
#include "Resources/ResolutionTable.h"

#include <windowsx.h>
#include <intrin.h>

namespace {
	struct ScreenSize {
		const char* name;
		int width;
		int height;
		int scale; // Of the status bar, a whole number so that the pictures stay sharp. The height divided by it must be at least 600
	};

	// The server sends map objects up to the diagonal of the largest one, see MapConstants.java of Frija-v113
	const ScreenSize kScreenSizes[] = {
		{ "800*600", 800, 600, 1 },
		{ "1024*720", 1024, 720, 1 },
		{ "1280*768", 1280, 768, 1 },
		{ "1600*900", 1600, 900, 1 },
		{ "1920*1080 (FHD)", 1920, 1080, 1 },
		{ "2560*1440 (2K)", 2560, 1440, 2 },
		{ "3840*2160 (4K)", 3840, 2160, 2 },
	};
	const int kDefaultIndex = 3; // 1600*900

	// Saved next to the other options of the client, the value is the width
	const char* const kRegistryName = "soScreenWidth";

	// Whether the client is the TMS121 build the V121 addresses were verified against
	bool IsV121() {
		return ClientVersion::Get() == ClientVersion::Id::V121;
	}

	// One of two values, chosen by the detected client version
	template <typename T>
	T Pick(T v113, T v121) {
		return IsV121() ? v121 : v113;
	}

	// All of these are expressions evaluated at run time: a static initializer would run when the DLL is loaded,
	// before ClientVersion::Init() knows the version, and would pick the TMS113 values.

	// Singletons
#define gGr2D (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF66FC, 0xDAAA78)))
#define gWndMan (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF194C, 0xDA4298)))
#define gInputSystem (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF1AAC, 0xDA4410)))
#define gConfig (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF16EC, 0xDA4018)))
	// TMS121 stores the stage as ZRef<CStage> at 0xDA6EF0; like every ZRef, the CStage pointer is at +4
#define gStage (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF34EC, 0xDA6EF4)))
#define gWvsContext (*reinterpret_cast<void**>(Pick<DWORD>(0x00BED280, 0xD9FB50)))
#define gStatusBar (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF1948, 0xDA4294)))
#define gGameMenu (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF6140, 0xDAA298)))
#define gShortCutMenu (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF6144, 0xDAA29C)))
#define gScreenMsg (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF3310, 0xDA6C40)))
#define gSlideNotice (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF5FF0, 0xDA9FE0)))
	// CRadioManager singleton; its radio window is re-created on a resolution change (see RelocateWindows)
#define gRadioManager (*reinterpret_cast<void**>(Pick<DWORD>(0x00BF1C44, 0x00DA45F0)))
	// The center of a dialog position, the only reader is at 0x00805A81 (TMS113) / CUIEventAlarm (TMS121)
#define gDialogCenterX (*reinterpret_cast<int*>(Pick<DWORD>(0x00BE5230, 0xD97370)))
	// The center of the NPC dialog (CUtilDlgEx). The client writes it when one is closed, so the next one
	// opens where the player has dragged it
#define gNpcDialogCenterX (*reinterpret_cast<int*>(Pick<DWORD>(0x00BE7398, 0xD99B00)))
#define gNpcDialogCenterY (*reinterpret_cast<int*>(Pick<DWORD>(0x00BE739C, 0xD99B04)))

	// CWnd
	const size_t kWndLayerOffset = 0x18;
#define kWndWidthOffset (Pick<size_t>(0x1C, 0x24)) // TMS121 gained m_pAnimationLayer/m_pOverlabLayer
#define kWndHeightOffset (Pick<size_t>(0x20, 0x28))
	// CWndMan
#define kOrgWindowOffset (Pick<size_t>(0xD4, 0x100))
#define kWindowHandleOffset (Pick<size_t>(0xA4, 0xD0))
	// ZList<CWnd *> of every window, the last one is on top
#define kWindowListTail (Pick<DWORD>(0x00BF6830, 0xDAAC38))
	const size_t kNodeSize = 0x10;
	const size_t kNodePrevOffset = 0x08;
	// CWvsContext
#define kTemporaryStatViewOffset (Pick<size_t>(0x2D74, 0x33BC))
	// CConfig, the saved position of windows
#define kConfigKeyOffset (Pick<size_t>(0x114, 0x11C))
#define kSavedXOffset (Pick<size_t>(0x120, 0x128))
#define kSavedYOffset (Pick<size_t>(0x1A8, 0x1C4))
#define kSavedCount (Pick<int>(34, 39))
	const int kMaxSavedCount = 39; // The larger of the two counts, for a fixed-size array
	// CInputSystem
	const size_t kMouseDeviceOffset = 0x0C; // Only in fullscreen
	const size_t kCursorXOffset = 0x938;
	const size_t kCursorYOffset = 0x93C;
	// CMapLoadable
	const size_t kPropFieldOffset = 0x30;

	// CStage, the message handler has the run time type
	const size_t kMsgHandlerOffset = 0x04;
	const size_t kIsKindOfIndex = 0x48 / sizeof(void*);
#define kInterStageRTTI (Pick<DWORD>(0x00BF2FB4, 0xDA6740))
#define kFieldRTTI (Pick<DWORD>(0x00BF2EA4, 0xDA6480))
#define kLimitedViewVTable (Pick<DWORD>(0x00B1842C, 0xcad7e4))

	static int nIndex = kDefaultIndex; // Chosen
	static const ScreenSize* pCurrent = &kScreenSizes[0]; // In use
	static const ScreenSize* pField = nullptr; // The last one in a map, the windows are placed for it
	static int nFieldScale = 1;
	static bool bLoaded = false;
	static bool bPending = false;
	static int nScale = 1; // In use

	// LeftAlignedUI: the status bar, FadeYesNo dialogs, the bar menus, screen messages and
	// the HP/MP flash use the 800x600 X coordinates instead of the centered ones
	static bool bLeftAlignedUI = false;
	static int nLeftOffset = 0; // Applied X offset, (UI width - 800) / 2

	int GetLeftAlignedOffset() {
		return (pCurrent->width / nScale - kScreenSizes[0].width) / 2;
	}

	ScreenSize GetUiSize(const ScreenSize& size, int scale) {
		return { size.name, size.width / scale, size.height / scale, 1 };
	}

	// The area for windows
	ScreenSize GetWindowArea(const ScreenSize& size, int scale) {
		return GetUiSize(size, scale);
	}

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	bool IsKindOf(void* pStage, DWORD dwRTTI) {
		void* pHandler = (BYTE*)pStage + kMsgHandlerOffset;
		typedef int(__thiscall* IsKindOf_t)(void* ecx, DWORD dwRTTI);
		return (*(IsKindOf_t**)pHandler)[kIsKindOfIndex](pHandler, dwRTTI) != 0;
	}

#pragma region Code
	static double dCenterX = 400.0;
	static double dCenterY = 300.0;
	static int nHoleY = 110;

	int GetScreenValue(const ScreenValue& value, int width, int height) {
		return (value.w * width + value.h * height) / 2 + value.offset + value.area * width * height;
	}

	const ScreenValue* ScreenValues(size_t& count) {
		return GetScreenValues(count);
	}

	bool TryReadInt(DWORD address, int& value) {
		__try {
			value = *(const int*)address;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	// Every value is compared first, so another client version is never changed
	bool CheckScreenValues() {
		size_t count = 0;
		const ScreenValue* values = ScreenValues(count);
		for (size_t i = 0; i < count; i++) {
			const ScreenValue& value = values[i];
			int actual = 0;
			if (!TryReadInt(value.address, actual)) {
				DEBUG(L"CheckScreenValues exception at " + Int2String(value.address));
				return false;
			}
			if (actual != value.old) {
				DEBUG(L"CheckScreenValues mismatch at " + Int2String(value.address) + L" expect=" + std::to_wstring(value.old) + L" got=" + std::to_wstring(actual));
				return false;
			}
		}
		if (!IsV121()) {
			// TMS113 has these centers in the image itself. TMS121 still has unpacked data there when
			// GetStartupInfoA is called (they are 400/400/300 by the time the window exists), so for
			// TMS121 they are only logged when the first stage is set, in set_stage_Hook.
			if (!(gDialogCenterX == 400 && gNpcDialogCenterX == 400 && gNpcDialogCenterY == 300)) {
				DEBUG(L"CheckScreenValues dialog centers: " + std::to_wstring(gDialogCenterX) + L"," + std::to_wstring(gNpcDialogCenterX) + L"," + std::to_wstring(gNpcDialogCenterY));
				return false;
			}
		}
		return true;
	}

	bool UnprotectScreenValues() {
		const DWORD kPageSize = 0x1000;
		DWORD dwLastPage = 0;
		size_t count = 0;
		const ScreenValue* values = ScreenValues(count);
		for (size_t i = 0; i < count; i++) {
			const ScreenValue& value = values[i];
			// A value can be on two pages
			for (DWORD address : { value.address, value.address + (DWORD)sizeof(int) - 1 }) {
				DWORD dwPage = address / kPageSize * kPageSize;
				if (dwPage == dwLastPage) {
					continue;
				}
				DWORD dwProtect;
				if (!VirtualProtect((void*)dwPage, kPageSize, PAGE_EXECUTE_READWRITE, &dwProtect)) {
					return false;
				}
				dwLastPage = dwPage;
			}
		}
		return true;
	}

	bool WriteCode(DWORD address, DWORD value) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)address, sizeof(value), PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)address = value;
		return VirtualProtect((void*)address, sizeof(value), dwProtect, &dwProtect) != FALSE;
	}

	void WriteScreenValues(int width, int height) {
		// Another patch on the same page may have restored its protection
		UnprotectScreenValues();
		size_t count = 0;
		const ScreenValue* values = ScreenValues(count);
		for (size_t i = 0; i < count; i++) {
			const ScreenValue& value = values[i];
			*(int*)value.address = GetScreenValue(value, width, height);
		}
		FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
		const ScreenSize area = GetWindowArea(*pCurrent, nScale);
		gDialogCenterX = area.width / 2;
		gNpcDialogCenterX = area.width / 2;
		gNpcDialogCenterY = area.height / 2;
		dCenterX = width / 2.0;
		dCenterY = height / 2.0;
		nHoleY = height / 2 - 190;
	}

	// Weather reads its position from double constants which other code also uses
	const DWORD(&WeatherCenterX())[2] { // fadd qword ptr [400.0]
		static const DWORD values[] = { Pick<DWORD>(0x0066F341, 0x006F6247), Pick<DWORD>(0x0066F3B2, 0x006F62B0) };
		return values;
	}
	const DWORD(&WeatherCenterY())[1] { // fadd qword ptr [300.0]
		static const DWORD values[] = { Pick<DWORD>(0x0066F362, 0x006F6268) };
		return values;
	}

	bool PatchFadd(DWORD address, double& value) {
		if (*(const WORD*)address != 0x05DC) {
			DEBUG(L"PatchFadd opcode mismatch at " + Int2String(address));
			return false;
		}
		const double current = **(const double**)(address + 2);
		if (current != value) {
			DEBUG(L"PatchFadd value mismatch at " + Int2String(address) + L" val=" + std::to_wstring(current));
			return false;
		}
		return WriteCode(address + 2, (DWORD)&value);
	}

	// The light hole of CField_LimitedView, its y is a byte in the code and doesn't fit
	// Set in Resolution::Hook() because Pick must run after ClientVersion::Init
	static DWORD dwHoleReturn1 = 0;
	static DWORD dwHoleReturn2 = 0;
	static DWORD dwHoleReturn3 = 0;
	__declspec(naked) void LimitedViewHole1() {
		__asm {
			add ecx, nHoleY
			mov dword ptr [ebp - 0x28], edx
			mov edx, dword ptr [eax]
			jmp dword ptr [dwHoleReturn1]
		}
	}
	__declspec(naked) void LimitedViewHole2() {
		__asm {
			add eax, nHoleY
			push eax
			mov eax, dword ptr [ebp - 0x3C]
			jmp dword ptr [dwHoleReturn2]
		}
	}
	__declspec(naked) void LimitedViewHole3() {
		__asm {
			add eax, nHoleY
			push edi
			push eax
			mov eax, dword ptr [ebp - 0x3C]
			jmp dword ptr [dwHoleReturn3]
		}
	}

	bool PatchJump(DWORD address, const BYTE* pOld, size_t size, void* pTarget) {
		if (memcmp((const void*)address, pOld, size) != 0) {
			DEBUG(L"PatchJump mismatch at " + Int2String(address) + L" bytes=" + Int2String(*(const DWORD*)address) + L"," + Int2String(*(const DWORD*)(address + 4)));
			return false;
		}
		DWORD dwProtect;
		if (!VirtualProtect((void*)address, size, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memset((void*)address, 0x90, size);
		*(BYTE*)address = 0xE9;
		*(DWORD*)(address + 1) = (DWORD)pTarget - (address + 5);
		VirtualProtect((void*)address, size, dwProtect, &dwProtect);
		return true;
	}

	bool PatchSpecialFields() {
		for (DWORD address : WeatherCenterX()) {
			if (!PatchFadd(address, dCenterX)) {
				return false;
			}
		}
		for (DWORD address : WeatherCenterY()) {
			if (!PatchFadd(address, dCenterY)) {
				return false;
			}
		}
		const BYTE hole1[] = { 0x83, 0xC1, 0x6E, 0x89, 0x55, 0xD8, 0x8B, 0x10 };
		const BYTE hole2[] = { 0x83, 0xC0, 0x6E, 0x50, 0x8B, 0x45, 0xC4 };
		const BYTE hole3[] = { 0x83, 0xC0, 0x6E, 0x57, 0x50, 0x8B, 0x45, 0xC4 };
		return PatchJump(Pick<DWORD>(0x0057E1F6, 0x005D5E2A), hole1, sizeof(hole1), LimitedViewHole1) &&
			PatchJump(Pick<DWORD>(0x0057E389, 0x005D5FBD), hole2, sizeof(hole2), LimitedViewHole2) &&
			PatchJump(Pick<DWORD>(0x0057E4CF, 0x005D6103), hole3, sizeof(hole3), LimitedViewHole3);
	}
#pragma endregion

#pragma region Relocate
	// IWzVector2D, a layer is one too
	namespace Vector {
		const size_t kPutOriginIndex = 0x64 / sizeof(void*);
		const size_t kGetRelXIndex = 0x68 / sizeof(void*);
		const size_t kGetRelYIndex = 0x70 / sizeof(void*);
		const size_t kRelMoveIndex = 0x90 / sizeof(void*);
		const size_t kGetOverlayIndex = 0xF8 / sizeof(void*); // IWzGr2DLayer
		const size_t kGetXIndex = 0x20 / sizeof(void*); // IWzShape2D::get_x, absolute X
		const size_t kGetYIndex = 0x28 / sizeof(void*); // IWzShape2D::get_y, absolute Y
		const size_t kGetZIndex = 0xB0 / sizeof(void*); // IWzGr2DLayer::get_z

		template <typename T>
		T Method(void* pVector, size_t index) {
			return reinterpret_cast<T>((*(void***)pVector)[index]);
		}

		void RelMove(void* pVector, int x, int y) {
			VARIANT vMissing;
			vMissing.vt = VT_ERROR;
			vMissing.scode = DISP_E_PARAMNOTFOUND;
			Method<HRESULT(__stdcall*)(void*, int, int, VARIANT, VARIANT)>(pVector, kRelMoveIndex)(pVector, x, y, vMissing, vMissing);
		}

		bool GetRelPos(void* pVector, int& x, int& y) {
			typedef HRESULT(__stdcall* Get_t)(void* pThis, int* pValue);
			return SUCCEEDED(Method<Get_t>(pVector, kGetRelXIndex)(pVector, &x)) &&
				SUCCEEDED(Method<Get_t>(pVector, kGetRelYIndex)(pVector, &y));
		}

		void SetOrigin(void* pVector, void* pOrigin) {
			int x = 0;
			int y = 0;
			if (!GetRelPos(pVector, x, y)) {
				return;
			}
			VARIANT vOrigin;
			vOrigin.vt = VT_UNKNOWN;
			vOrigin.punkVal = (IUnknown*)pOrigin;
			Method<HRESULT(__stdcall*)(void*, VARIANT)>(pVector, kPutOriginIndex)(pVector, vOrigin);
			RelMove(pVector, x, y);
		}
	}

	// The status bar is one 800x600 block at the bottom center. Its layers hang on this vector instead of
	// the window origin, so the positions inside the block never change. Kept for the whole session
	static void* pBarOrigin = nullptr;
	// The status bar layers that call IWzVector2D::Putorigin(GetOrgWindow()) in CUIStatusBar::OnCreate, plus
	// CWnd::m_pLayer. TMS121: 0x14E0, 0x14E8, 0x14EC, 0x14F0, 0x13C8..0x13D4, 0x14D4 (same order as TMS113:
	// 0x924, 0x92C, 0x930, 0x934, 0x818..0x824, 0x918). The other layer fields in the object are children of
	// these (or hang on other origins) and must not be moved.
	const size_t kStatusBarLayerOffsets113[] = { 0x18, 0x924, 0x92C, 0x930, 0x934, 0x818, 0x81C, 0x820, 0x824, 0x918 };
	const size_t kStatusBarLayerOffsets121[] = { 0x18, 0x14E0, 0x14E8, 0x14EC, 0x14F0, 0x13C8, 0x13CC, 0x13D0, 0x13D4, 0x14D4 };
	const size_t* StatusBarLayerOffsets(size_t& count) {
		if (IsV121()) {
			count = _countof(kStatusBarLayerOffsets121);
			return kStatusBarLayerOffsets121;
		}
		count = _countof(kStatusBarLayerOffsets113);
		return kStatusBarLayerOffsets113;
	}
#define PcCreateObject_Vector2D (reinterpret_cast<void(__cdecl*)(const wchar_t* sName, void** ppVector, void* pOuter)>(Pick<DWORD>(0x00448DE9, 0x0045269F)))
	// IWzGr2D::Getcenter, adds a reference
#define IWzGr2D__Getcenter (reinterpret_cast<void** (__thiscall*)(void* ecx, void** ppCenter)>(Pick<DWORD>(0x004379AC, 0x0043D8BC)))
	// The block is placed in the UI size, but the origin is the center of the screen
	void ResetBarOrigin() {
		if (pBarOrigin != nullptr) {
			const ScreenSize ui = GetUiSize(*pCurrent, nScale);
			const int nX = bLeftAlignedUI ? -pCurrent->width / 2 : (ui.width - kScreenSizes[0].width - pCurrent->width) / 2;
			Vector::RelMove(pBarOrigin, nX, ui.height - kScreenSizes[0].height - pCurrent->height / 2);
		}
	}

	// A vector that hangs on the center of the screen
	void* CreateOrigin() {
		void* pCenter = nullptr;
		void* pVector = nullptr;
		IWzGr2D__Getcenter(gGr2D, &pCenter);
		PcCreateObject_Vector2D(L"Shape2D#Vector2D", &pVector, nullptr);
		if (pCenter == nullptr || pVector == nullptr) {
			return nullptr;
		}
		Vector::SetOrigin(pVector, pCenter);
		((IUnknown*)pCenter)->Release();
		return pVector;
	}

	// The buff icons hang on the center of the screen, which also is the camera. Windows and icons are larger, the camera
	// isn't, so the icons get their own center. The weather is the opposite: it belongs to the map, but hangs on the
	// origin of the windows. Both are kept for the whole session
	static void* pUiCenter = nullptr;
	static void* pScreenOrigin = nullptr;

	void ResetOrigins() {
		if (pUiCenter != nullptr && pScreenOrigin != nullptr) {
			const ScreenSize area = GetWindowArea(*pCurrent, nScale);
			Vector::RelMove(pUiCenter, (area.width - pCurrent->width) / 2, (area.height - pCurrent->height) / 2);
			Vector::RelMove(pScreenOrigin, -pCurrent->width / 2, -pCurrent->height / 2);
		}
	}

	void CreateOrigins() {
		void* pOrgWindow = gWndMan == nullptr ? nullptr : Field<void*>(gWndMan, kOrgWindowOffset);
		if (pUiCenter != nullptr || pOrgWindow == nullptr) {
			return;
		}
		pUiCenter = CreateOrigin();
		pScreenOrigin = CreateOrigin();
		ResetOrigins();
	}

	void** GetOrigin(void* pVector, void** ppResult) {
		((IUnknown*)pVector)->AddRef();
		*ppResult = pVector;
		return ppResult;
	}

	// The getter of CWndMan for the origin of the windows, adds a reference
#define CWndMan__GetOrgWindow (reinterpret_cast<void** (__thiscall*)(void* ecx, void** ppOrgWindow)>(Pick<DWORD>(0x0048E3BD, 0x004A7347)))
	void** __fastcall GetBuffOrigin(void* ecx, void* edx, void** ppResult) {
		return pUiCenter != nullptr ? GetOrigin(pUiCenter, ppResult) : IWzGr2D__Getcenter(ecx, ppResult);
	}
	void** __fastcall GetWeatherOrigin(void* ecx, void* edx, void** ppResult) {
		return pScreenOrigin != nullptr ? GetOrigin(pScreenOrigin, ppResult) : CWndMan__GetOrgWindow(ecx, ppResult);
	}
	// The HP/MP flash spawners ask for the org window here; give them the bar origin instead (see InitLeftAlignedUI)
	void** __fastcall GetBarOrigin(void* ecx, void* edx, void** ppResult) {
		const bool bUseBar = bLeftAlignedUI && pBarOrigin != nullptr;
		DEBUG(L"LeftAlignedUI GetBarOrigin caller=" + Int2String((ULONG_PTR)_ReturnAddress()) + L" useBar=" + std::to_wstring((int)bUseBar));
		return bUseBar ? GetOrigin(pBarOrigin, ppResult) : CWndMan__GetOrgWindow(ecx, ppResult);
	}

	bool RedirectCall(DWORD address, void* pOld, void* pNew) {
		if (*(const BYTE*)address != 0xE8 || *(const DWORD*)(address + 1) != (DWORD)pOld - (address + 5)) {
			return false;
		}
		return WriteCode(address + 1, (DWORD)pNew - (address + 5));
	}

	bool RedirectOrigins() {
		return RedirectCall(Pick<DWORD>(0x007B7BED, 0x008953E3), IWzGr2D__Getcenter, GetBuffOrigin) &&
			RedirectCall(Pick<DWORD>(0x007B7E98, 0x0089568E), IWzGr2D__Getcenter, GetBuffOrigin) &&
			RedirectCall(Pick<DWORD>(0x00670074, 0x006F6F7B), CWndMan__GetOrgWindow, GetWeatherOrigin) &&
			RedirectCall(Pick<DWORD>(0x006701C4, 0x006F70CB), CWndMan__GetOrgWindow, GetWeatherOrigin);
	}

	void AttachStatusBar(void* pStatusBar) {
		if (pBarOrigin == nullptr) {
			pBarOrigin = CreateOrigin();
			if (pBarOrigin == nullptr) {
				return;
			}
			ResetBarOrigin();
			Gr2D::AddScaledOrigin(pBarOrigin);
		}
		size_t count = 0;
		const size_t* pOffsets = StatusBarLayerOffsets(count);
		for (size_t i = 0; i < count; i++) {
			void* pLayer = Field<void*>(pStatusBar, pOffsets[i]);
			if (pLayer != nullptr) {
				Vector::SetOrigin(pLayer, pBarOrigin);
				Gr2D::SetLayerScaled(pLayer, true); // The client may have looked for a window before the origin was set
			}
		}
	}

	// CUIStatusBar::CUIStatusBar
	static void* (__thiscall* _CUIStatusBar__ctor)(void* ecx) = nullptr;
	void* __fastcall CUIStatusBar__ctor_Hook(void* ecx, void* edx) {
		void* pStatusBar = _CUIStatusBar__ctor(ecx);
		AttachStatusBar(pStatusBar);
		QuickSlot::AdjustPosition(pStatusBar);
		return pStatusBar;
	}

	// Windows with a position in one byte of the code, or which are a picture of the 800x600 screen
	struct FixedWindow {
		int left; // -1 if it is already in the table of screen values
		int top;
		int width;
		int height;
	};
	const FixedWindow kFixedWindows[] = {
		{ 0, 0, 800, 600 }, // Aran skill guide
		{ 12, 100, 775, 425 },
		{ 67, 0, 666, 524 },
		{ 111, 107, 578, 386 }, // Family chart
		{ -1, 25, 290, 541 },
		{ -1, 48, 406, 424 },
		{ -1, 97, 286, 146 },
	};

	// void __thiscall CWnd::CreateWnd(void *this, int l, int t, int w, int h, int z, int bScreenCoord, void *pData, int bSetFocus)
	static void(__thiscall* _CWnd__CreateWnd)(void* ecx, int l, int t, int w, int h, int z, int bScreenCoord, void* pData, int bSetFocus) = nullptr;
	void __fastcall CWnd__CreateWnd_Hook(void* ecx, void* edx, int l, int t, int w, int h, int z, int bScreenCoord, void* pData, int bSetFocus) {
		const ScreenSize area = GetWindowArea(*pCurrent, nScale);
		for (const FixedWindow& window : kFixedWindows) {
			if (w == window.width && h == window.height && t == window.top && (l == window.left || window.left < 0)) {
				if (window.left >= 0) {
					l += (area.width - kScreenSizes[0].width) / 2;
				}
				t += (area.height - kScreenSizes[0].height) / 2;
				break;
			}
		}
		_CWnd__CreateWnd(ecx, l, t, w, h, z, bScreenCoord, pData, bSetFocus);
	}

	// Every window hangs on this vector, its origin is the center of the screen
	void ResetOrgWindow() {
		void* pOrgWindow = Field<void*>(gWndMan, kOrgWindowOffset);
		if (pOrgWindow != nullptr) {
			Vector::RelMove(pOrgWindow, -pCurrent->width / 2, -pCurrent->height / 2);
		}
	}

	template <typename F>
	void ForEachWindow(F function) {
		for (BYTE* pData = *(BYTE**)kWindowListTail; pData != nullptr;) {
			void* pWnd = *(void**)pData;
			BYTE* pPrev = *(BYTE**)(pData - kNodeSize + kNodePrevOffset);
			pData = pPrev == nullptr ? nullptr : pPrev + kNodeSize;
			// CWndMan is a window too
			if (pWnd != nullptr && pWnd != gWndMan && Field<void*>(pWnd, kWndLayerOffset) != nullptr) {
				function(pWnd);
			}
		}
	}

#pragma region LeftAlignedUI
	// The two fixed X values that are patched while LeftAlignedUI is on. The original values are the
	// 800x600 X coordinate of each element. The operand is the dword after the push opcode (0x68).
	struct LeftAlignedSite {
		DWORD address; // The immediate dword
		DWORD original;
		const wchar_t* name;
	};
	const LeftAlignedSite kLeftAlignedSites113[] = {
		{ 0x008B1499, 504, L"CUIScreenMsg::LayoutScrMsg x" },
		{ 0x008B17A5, 504, L"CUIScreenMsg::MoveUp x" },
	};
	const LeftAlignedSite kLeftAlignedSites121[] = {
		{ 0x009D3E2A, 504, L"CUIScreenMsg::LayoutScrMsg x" },
		{ 0x009D4136, 504, L"CUIScreenMsg::MoveUp x" },
	};
	const LeftAlignedSite* LeftAlignedSites(size_t& count) {
		if (IsV121()) {
			count = _countof(kLeftAlignedSites121);
			return kLeftAlignedSites121;
		}
		count = _countof(kLeftAlignedSites113);
		return kLeftAlignedSites113;
	}

	bool CheckLeftAlignedSites() {
		size_t count = 0;
		const LeftAlignedSite* sites = LeftAlignedSites(count);
		for (size_t i = 0; i < count; i++) {
			const LeftAlignedSite& site = sites[i];
			if (*(const BYTE*)(site.address - 1) != 0x68 || *(const DWORD*)site.address != site.original) {
				DEBUG(std::wstring(L"LeftAlignedUI: code mismatch at ") + site.name + L" addr=" + Int2String(site.address));
				return false;
			}
		}
		return true;
	}

	bool WriteLeftAlignedValue(DWORD address, DWORD value) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)address, sizeof(value), PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)address = value;
		const bool ok = VirtualProtect((void*)address, sizeof(value), dwProtect, &dwProtect) != FALSE;
		FlushInstructionCache(GetCurrentProcess(), (void*)address, sizeof(value));
		return ok;
	}

	bool WriteLeftAlignedSites(int offset) {
		size_t count = 0;
		const LeftAlignedSite* sites = LeftAlignedSites(count);
		for (size_t i = 0; i < count; i++) {
			const LeftAlignedSite& site = sites[i];
			const DWORD value = (DWORD)((int)site.original - offset);
			if (!WriteLeftAlignedValue(site.address, value)) {
				DEBUG(std::wstring(L"LeftAlignedUI: unable to write ") + site.name);
				return false;
			}
		}
		return true;
	}

	// The IGObj vtable of CUIFadeYesNo, CUIGameMenu and CUIShortCutMenu
	bool IsLeftAlignedFadeWnd(void* pWnd) {
		if (!bLeftAlignedUI || pWnd == nullptr) {
			return false;
		}
		const DWORD vtable = *(const DWORD*)pWnd;
		return vtable == Pick<DWORD>(0x00B180B8, 0x00CAD43C) ||
			vtable == Pick<DWORD>(0x00B20230, 0x00CB6928) ||
			vtable == Pick<DWORD>(0x00B202C8, 0x00CB69C4);
	}

	// void __thiscall CFadeWnd::SetOption(this, a0, a, a1, pt0, pt, pt1, t0, t, t1)
	static void(__thiscall* _CFadeWnd__SetOption)(void* ecx, int a0, int a, int a1, POINT pt0, POINT pt, POINT pt1, int t0, int t, int t1) = nullptr;
	void __fastcall CFadeWnd__SetOption_Hook(void* ecx, void* edx, int a0, int a, int a1, POINT pt0, POINT pt, POINT pt1, int t0, int t, int t1) {
		if (IsLeftAlignedFadeWnd(ecx)) {
			const int offset = GetLeftAlignedOffset();
			pt0.x -= offset;
			pt.x -= offset;
			pt1.x -= offset;
		}
		_CFadeWnd__SetOption(ecx, a0, a, a1, pt0, pt, pt1, t0, t, t1);
	}

	// Move an existing CUIFadeYesNo / CUIGameMenu / CUIShortCutMenu to the new offset. CFadeWnd::Fade
	// RelMoves the layer to m_pt on fade-in, so all three stored points have to change as well.
	void AdjustLeftAlignedFadeWnds(int delta) {
		if (!bLeftAlignedUI || delta == 0) {
			return;
		}
		// CFadeWnd stores the three points at +0x8C/+0x94/+0x9C on TMS113, +0xA4/+0xAC/+0xB4 on TMS121
		const size_t nPt0 = Pick<size_t>(0x8C, 0xA4);
		const size_t nPt = Pick<size_t>(0x94, 0xAC);
		const size_t nPt1 = Pick<size_t>(0x9C, 0xB4);
		ForEachWindow([delta, nPt0, nPt, nPt1](void* pWnd) {
			if (!IsLeftAlignedFadeWnd(pWnd)) {
				return;
			}
			Field<int>(pWnd, nPt0) += delta; // m_pt0.x
			Field<int>(pWnd, nPt) += delta; // m_pt.x
			Field<int>(pWnd, nPt1) += delta; // m_pt1.x
			void* pLayer = Field<void*>(pWnd, kWndLayerOffset);
			int x = 0;
			int y = 0;
			if (pLayer != nullptr && Vector::GetRelPos(pLayer, x, y)) {
				Vector::RelMove(pLayer, x + delta, y);
			}
			DEBUG(L"LeftAlignedUI fade wnd=" + Int2String((ULONG_PTR)pWnd) + L" delta=" + std::to_wstring(delta));
		});
	}

	// The HP/MP flash spawners (TMS121 sub_A21055/sub_A212E9, TMS113 sub_8EF8F7/sub_8EFB93) load their layer
	// with CAnimationDisplayer::LoadLayer on pOrgWindow, at (218,580)/(326,580), with the HP/MP gauge layer
	// (+0x818/+0x81C on TMS113, +0x13C8/+0x13CC on TMS121) as overlay. Their
	// GetOrgWindow calls are redirected to GetBarOrigin in InitLeftAlignedUI, so the layer is created directly
	// on pBarOrigin (the same origin as the gauge layers) with its coordinates unchanged. Patching only the X
	// immediates instead put them at the wrong place (behind/off the bar).
	// The registration hook below only logs the flash layer (diagnosis: absolute position and z against the gauge).
	static void(__thiscall* _CAnimationDisplayer__RegisterOneTimeAnimation)(void* ecx, void* pLayer, int nDuration) = nullptr;

	void* GetOverlayLayer(void* pLayer) {
		VARIANT vOverlay;
		VariantInit(&vOverlay);
		typedef HRESULT(__stdcall* Get_t)(void* pThis, VARIANT* pValue);
		void* pOverlay = nullptr;
		if (SUCCEEDED(Vector::Method<Get_t>(pLayer, Vector::kGetOverlayIndex)(pLayer, &vOverlay)) && vOverlay.vt == VT_UNKNOWN) {
			pOverlay = vOverlay.punkVal;
		}
		VariantClear(&vOverlay);
		return pOverlay;
	}

	bool GetAbsPos(void* pVector, int& x, int& y) {
		typedef HRESULT(__stdcall* Get_t)(void* pThis, int* pValue);
		return SUCCEEDED(Vector::Method<Get_t>(pVector, Vector::kGetXIndex)(pVector, &x)) &&
			SUCCEEDED(Vector::Method<Get_t>(pVector, Vector::kGetYIndex)(pVector, &y));
	}

	int GetLayerZ(void* pLayer) {
		typedef HRESULT(__stdcall* Get_t)(void* pThis, int* pValue);
		int z = 0;
		Vector::Method<Get_t>(pLayer, Vector::kGetZIndex)(pLayer, &z);
		return z;
	}

	// By registration time the spawner's raw_Animate has moved the lt to (618,880) at 1600x900
	// (the original (218,580)/(326,580) plus the centered offset), which puts the frame off-screen.
	// Put it back on the bar origin pad before it is drawn.
	void FixHpMpFlash(void* pLayer) {
		if (pLayer == nullptr || gStatusBar == nullptr) {
			return;
		}
		void* pOverlay = GetOverlayLayer(pLayer);
		void* pHpGauge = Field<void*>(gStatusBar, Pick<size_t>(0x818, 0x13C8));
		void* pMpGauge = Field<void*>(gStatusBar, Pick<size_t>(0x81C, 0x13CC));
		const bool bHp = pOverlay == pHpGauge;
		const bool bMp = pOverlay == pMpGauge;
		if (!bHp && !bMp) {
			return;
		}
		const int nX = bHp ? 218 : 326;
		int x = 0;
		int y = 0;
		Vector::GetRelPos(pLayer, x, y);
		Vector::RelMove(pLayer, nX, 580);
		int ax = 0;
		int ay = 0;
		GetAbsPos(pLayer, ax, ay);
		int gx = 0;
		int gy = 0;
		GetAbsPos(bHp ? pHpGauge : pMpGauge, gx, gy);
		DEBUG(std::wstring(bHp ? L"LeftAlignedUI HpFlash register" : L"LeftAlignedUI MpFlash register") +
			L" was=(" + std::to_wstring(x) + L"," + std::to_wstring(y) + L") abs=(" + std::to_wstring(ax) + L"," + std::to_wstring(ay) +
			L") z=" + std::to_wstring(GetLayerZ(pLayer)) + L" gaugeAbs=(" + std::to_wstring(gx) + L"," + std::to_wstring(gy) +
			L") gaugeZ=" + std::to_wstring(GetLayerZ(bHp ? pHpGauge : pMpGauge)));
	}

	void __fastcall CAnimationDisplayer__RegisterOneTimeAnimation_Hook(void* ecx, void* edx, void* pLayer, int nDuration) {
		FixHpMpFlash(pLayer);
		_CAnimationDisplayer__RegisterOneTimeAnimation(ecx, pLayer, nDuration);
	}

	// On TMS113 RegisterOneTimeAnimation takes only the layer (retn 4, no duration), so it needs
	// its own hook with the matching stack layout.
	static void(__thiscall* _CAnimationDisplayer__RegisterOneTimeAnimation113)(void* ecx, void* pLayer) = nullptr;
	void __fastcall CAnimationDisplayer__RegisterOneTimeAnimation113_Hook(void* ecx, void* edx, void* pLayer) {
		FixHpMpFlash(pLayer);
		_CAnimationDisplayer__RegisterOneTimeAnimation113(ecx, pLayer);
	}

	bool InitLeftAlignedUI() {
		bLeftAlignedUI = false;
		nLeftOffset = 0;
		if (!Config::IsLeftAlignedUI) {
			DEBUG(L"LeftAlignedUI off (version=" + std::to_wstring((int)ClientVersion::Get()) + L" config=" + std::to_wstring((int)Config::IsLeftAlignedUI) + L")");
			return true;
		}
		if (!CheckLeftAlignedSites()) {
			DEBUG(L"LeftAlignedUI: code check failed");
			return false;
		}
		const BYTE setOptionCode[] = { 0x55, 0x8B, 0xEC };
		const DWORD dwSetOption = Pick<DWORD>(0x0052E770, 0x0056D212);
		if (memcmp((const void*)dwSetOption, setOptionCode, sizeof(setOptionCode)) != 0) {
			DEBUG(L"LeftAlignedUI: CFadeWnd::SetOption code mismatch");
			return false;
		}
		SADDR(&_CFadeWnd__SetOption, dwSetOption);
		if (!SHOOK(true, &_CFadeWnd__SetOption, CFadeWnd__SetOption_Hook)) {
			DEBUG(L"LeftAlignedUI: CFadeWnd::SetOption hook failed");
			return false;
		}
		if (!RedirectCall(Pick<DWORD>(0x008EF9F1, 0x00A2114F), CWndMan__GetOrgWindow, GetBarOrigin) ||
			!RedirectCall(Pick<DWORD>(0x008EFC8D, 0x00A213E3), CWndMan__GetOrgWindow, GetBarOrigin)) {
			DEBUG(L"LeftAlignedUI: HP/MP flash origin redirect failed");
			return false;
		}
		DEBUG(L"LeftAlignedUI: HP/MP flash origin redirected to bar origin");
		// Both versions start with mov eax, <singleton> in RegisterOneTimeAnimation
		const BYTE registerCode113[] = { 0xB8, 0x94, 0x30, 0xAA, 0x00 };
		const BYTE registerCode121[] = { 0xB8, 0xDC, 0x6C, 0xC2, 0x00 };
		const BYTE* registerCode = IsV121() ? registerCode121 : registerCode113;
		const DWORD dwRegister = Pick<DWORD>(0x004365D3, 0x0043C327);
		if (memcmp((const void*)dwRegister, registerCode, sizeof(registerCode113)) != 0) {
			DEBUG(L"LeftAlignedUI: CAnimationDisplayer::RegisterOneTimeAnimation code mismatch");
			return false;
		}
		bool bRegisterHooked;
		if (IsV121()) {
			SADDR(&_CAnimationDisplayer__RegisterOneTimeAnimation, dwRegister);
			bRegisterHooked = SHOOK(true, &_CAnimationDisplayer__RegisterOneTimeAnimation, CAnimationDisplayer__RegisterOneTimeAnimation_Hook);
		}
		else {
			SADDR(&_CAnimationDisplayer__RegisterOneTimeAnimation113, dwRegister);
			bRegisterHooked = SHOOK(true, &_CAnimationDisplayer__RegisterOneTimeAnimation113, CAnimationDisplayer__RegisterOneTimeAnimation113_Hook);
		}
		if (!bRegisterHooked) {
			DEBUG(L"LeftAlignedUI: CAnimationDisplayer::RegisterOneTimeAnimation hook failed");
			return false;
		}
		bLeftAlignedUI = true;
		DEBUG(L"LeftAlignedUI on");
		return true;
	}
#pragma endregion

	// A vector calculates its position once per frame and doesn't notice that its origin has moved. Moving
	// a window to where it is makes it calculate again, or the client reads and saves a wrong position
	void RefreshWindows() {
		ForEachWindow([](void* pWnd) {
			void* pLayer = Field<void*>(pWnd, kWndLayerOffset);
			int x = 0;
			int y = 0;
			if (Vector::GetRelPos(pLayer, x, y)) {
				Vector::RelMove(pLayer, x, y);
			}
		});
	}

	// The notice at the top gets its width when it is created. The text is kept to create it again
	static char* pNoticeText = nullptr; // The client's ZXString, only a pointer with a reference count
#define ZXString__Assign (reinterpret_cast<char** (__thiscall*)(char** ecx, char* const* pSource)>(Pick<DWORD>(0x00419048, 0x0041B333)))
#define CreateSlideNotice (reinterpret_cast<void(__cdecl*)()>(Pick<DWORD>(0x00A490FB, 0x00BC44B7)))
#define CWnd__CloseWnd (reinterpret_cast<void(__thiscall*)(void* ecx)>(Pick<DWORD>(0x009FBFE0, 0x00B6B7C8)))
	// void __thiscall CSlideNotice::SetText(void *this, ZXString<char> sText), releases the text
	static void(__thiscall* _CSlideNotice__SetText)(void* ecx, char* sText) = nullptr;
	void __fastcall CSlideNotice__SetText_Hook(void* ecx, void* edx, char* sText) {
		ZXString__Assign(&pNoticeText, &sText);
		_CSlideNotice__SetText(ecx, sText);
	}

	void ResizeSlideNotice() {
		if (gSlideNotice == nullptr || pNoticeText == nullptr || Field<int>(gSlideNotice, kWndWidthOffset) == GetWindowArea(*pCurrent, nScale).width) {
			return;
		}
		// The same calls as the client, the destructor clears the pointer
		CWnd__CloseWnd(gSlideNotice);
		if (gSlideNotice != nullptr) {
			void* pRefCount = (BYTE*)gSlideNotice + 2 * sizeof(void*);
			(*(void(__thiscall***)(void* ecx, int bDelete))pRefCount)[0](pRefCount, TRUE);
		}
		CreateSlideNotice();
		if (gSlideNotice != nullptr) {
			char* sText = nullptr;
			ZXString__Assign(&sText, &pNoticeText);
			_CSlideNotice__SetText(gSlideNotice, sText);
		}
	}
#define CTemporaryStatView__AdjustPosition (reinterpret_cast<void(__thiscall*)(void* ecx)>(Pick<DWORD>(0x007B66C3, 0x00893E68)))
#define CUIScreenMsg__AdjustPosition (reinterpret_cast<void(__thiscall*)(void* ecx)>(Pick<DWORD>(0x008B13B0, 0x009D3D41)))
// CRadioManager::ShowUI: creates the CUIRadio window when shown, destroys it when hidden
#define RadioManager__ShowUI (reinterpret_cast<void(__thiscall*)(void* ecx, int bShow)>(Pick<DWORD>(0x00738474, 0x007E618F)))
#define CWnd__GetAbsLeft (reinterpret_cast<int(__thiscall*)(void* pMsgHandler)>(Pick<DWORD>(0x009FC2E4, 0x00B6BAD3)))
#define CWnd__GetAbsTop (reinterpret_cast<int(__thiscall*)(void* pMsgHandler)>(Pick<DWORD>(0x009FC366, 0x00B6BB55)))
#define CWnd__MoveWnd (reinterpret_cast<void(__thiscall*)(void* ecx, int l, int t)>(Pick<DWORD>(0x00498412, 0x004B2589)))
	// The buff icons are drawn and clicked at the same place: both use the screen width
	void AdjustBuffs() {
		if (gWvsContext != nullptr) {
			CTemporaryStatView__AdjustPosition((BYTE*)gWvsContext + kTemporaryStatViewOffset);
		}
	}

	int Clamp(int value, int low, int high) {
		return value > high ? max(low, high) : max(low, value);
	}

	void RelocateWindow(void* pWnd, const ScreenSize& from, const ScreenSize& to) {
		const int kEdge = 40; // The client keeps up to 40 pixels between a window and the right edge
		const int w = Field<int>(pWnd, kWndWidthOffset);
		const int h = Field<int>(pWnd, kWndHeightOffset);
		void* pMsgHandler = (BYTE*)pWnd + sizeof(void*);
		const int oldX = CWnd__GetAbsLeft(pMsgHandler);
		const int oldY = CWnd__GetAbsTop(pMsgHandler);
		const int right = from.width - oldX - w;
		int x = oldX;
		int y = oldY;
		if (pWnd == gGameMenu || pWnd == gShortCutMenu) {
			// They open above the buttons of the status bar. LeftAlignedUI already moved their X in SetScreenSize
			if (!bLeftAlignedUI) {
				x += (to.width - from.width) / 2;
			}
			y += to.height - from.height;
		}
		else {
			if (abs(oldX - right) <= 2) {
				x = (to.width - w) / 2;
				if (oldY > kEdge) {
					y += (to.height - from.height) / 2;
				}
			}
			else if (right <= kEdge && oldX > kEdge) {
				x = to.width - w - right;
			}
			// LeftAlignedUI stores 800x600 X coordinates, which can be negative relative to pOrgWindow at larger sizes
			if (!(bLeftAlignedUI && IsLeftAlignedFadeWnd(pWnd))) {
				x = Clamp(x, 0, to.width - w);
			}
			y = Clamp(y, 0, to.height - h);
		}
		if (x != oldX || y != oldY) {
			CWnd__MoveWnd(pWnd, x, y);
		}
	}

	// The client opens a window where it was closed, without a check. The size of the window isn't known before it is open,
	// so the first time after a change it is moved into the screen in the next update, before it is drawn. After that the
	// player may put it partly outside again. The positions in the registry can be from another screen size as well
	static bool isPositionChecked[kMaxSavedCount] = {};
	struct OpenedPosition {
		int index;
		int x;
		int y;
	};
	static std::vector<OpenedPosition> openedPositions;

	void AddOpenedPosition(int index, int x, int y) {
		if (index >= 0 && index < kSavedCount && !isPositionChecked[index]) {
			openedPositions.push_back({ index, x, y });
		}
	}

	// void __thiscall CConfig::GetUIWndPos(void *this, int index, int *pX, int *pY, int *pOption) (TMS113)
	static void(__thiscall* _CConfig__GetUIWndPos)(void* ecx, int index, int* pX, int* pY, int* pOption) = nullptr;
	void __fastcall CConfig__GetUIWndPos_Hook(void* ecx, void* edx, int index, int* pX, int* pY, int* pOption) {
		_CConfig__GetUIWndPos(ecx, index, pX, pY, pOption);
		AddOpenedPosition(index, *pX, *pY);
	}

	// TMS113, the same with a text, only for index 6. It writes nothing for any other
	static void(__thiscall* _CConfig__GetUIWndPosText)(void* ecx, int index, int* pX, int* pY, int* pOption, void* pText) = nullptr;
	void __fastcall CConfig__GetUIWndPosText_Hook(void* ecx, void* edx, int index, int* pX, int* pY, int* pOption, void* pText) {
		_CConfig__GetUIWndPosText(ecx, index, pX, pY, pOption, pText);
		if (index == 6) {
			AddOpenedPosition(index, *pX, *pY);
		}
	}

	// TMS121 merges the two functions into one that only handles index 6
	static void(__thiscall* _CConfig__GetUIWndPos121)(void* ecx, int index, int* pX, int* pY, int* pOption, void* pText) = nullptr;
	void __fastcall CConfig__GetUIWndPos121_Hook(void* ecx, void* edx, int index, int* pX, int* pY, int* pOption, void* pText) {
		_CConfig__GetUIWndPos121(ecx, index, pX, pY, pOption, pText);
		if (index == 6) {
			AddOpenedPosition(index, *pX, *pY);
		}
	}

	void CheckOpenedWindows() {
		if (openedPositions.empty()) {
			return;
		}
		const ScreenSize area = GetWindowArea(*pCurrent, nScale);
		ForEachWindow([&](void* pWnd) {
			if (pWnd == gStatusBar || pWnd == gSlideNotice) {
				return;
			}
			void* pMsgHandler = (BYTE*)pWnd + sizeof(void*);
			const int x = CWnd__GetAbsLeft(pMsgHandler);
			const int y = CWnd__GetAbsTop(pMsgHandler);
			for (const OpenedPosition& position : openedPositions) {
				if (position.x != x || position.y != y) {
					continue;
				}
				isPositionChecked[position.index] = true;
				const int newX = Clamp(x, 0, area.width - Field<int>(pWnd, kWndWidthOffset));
				const int newY = Clamp(y, 0, area.height - Field<int>(pWnd, kWndHeightOffset));
				if (newX != x || newY != y) {
					CWnd__MoveWnd(pWnd, newX, newY);
				}
				break;
			}
		});
		openedPositions.clear();
	}

	void RelocateWindows(const ScreenSize& from, const ScreenSize& to) {
		std::fill(std::begin(isPositionChecked), std::end(isPositionChecked), false);
		openedPositions.clear();
		ForEachWindow([&](void* pWnd) {
			if (pWnd != gStatusBar && pWnd != gSlideNotice) {
				if (Gr2D::IsLayerScaled(Field<void*>(pWnd, kWndLayerOffset))) {
					RelocateWindow(pWnd, GetUiSize(from, nFieldScale), GetUiSize(to, nScale));
				}
				else {
					RelocateWindow(pWnd, from, to);
				}
			}
		});
		const ScreenSize oldArea = GetWindowArea(from, nFieldScale);
		const ScreenSize area = GetWindowArea(to, nScale);
		if (gConfig != nullptr) {
			// Closed windows, CheckOpenedWindows does the rest when they are opened
			for (int i = 0; i < kSavedCount; i++) {
				int& x = Field<int>(gConfig, kSavedXOffset + i * sizeof(int));
				int& y = Field<int>(gConfig, kSavedYOffset + i * sizeof(int));
				x = min(x, area.width - 20);
				y = min(y, area.height - 20);
			}
		}
		if (gWvsContext != nullptr) {
			// The party search remocon layers. TMS121 positions them at creation from the current screen
			// width (get_screen_width() - 3 - width), so only the ones created before the change are moved
			const size_t kStateIconOffsets113[] = { 0x2F24, 0x2F28 };
			const size_t kStateIconOffsets121[] = { 0x3588, 0x358C };
			const size_t* pStateIconOffsets = IsV121() ? kStateIconOffsets121 : kStateIconOffsets113;
			const size_t nStateIconOffsets = IsV121() ? _countof(kStateIconOffsets121) : _countof(kStateIconOffsets113);
			for (size_t i = 0; i < nStateIconOffsets; i++) {
				void* pLayer = Field<void*>(gWvsContext, pStateIconOffsets[i]);
				int x = 0;
				int y = 0;
				if (pLayer != nullptr && Vector::GetRelPos(pLayer, x, y)) {
					Vector::RelMove(pLayer, x + area.width - oldArea.width, y);
				}
			}
		}
		if (gScreenMsg != nullptr) {
			CUIScreenMsg__AdjustPosition(gScreenMsg);
		}
		// The radio window positions itself at creation, so re-create it at the new size. The manager
		// has the same layout in both versions: byte +0x08 is m_bPlaying, the ZRef<CUIRadio> is at +0x24
		if (gRadioManager != nullptr && Field<DWORD>(gRadioManager, 0x08) != 0) {
			RadioManager__ShowUI(gRadioManager, FALSE);
			RadioManager__ShowUI(gRadioManager, TRUE);
		}
	}
#define CMapLoadable__RestoreViewRange (reinterpret_cast<void(__thiscall*)(void* ecx)>(Pick<DWORD>(0x00670D82, 0x006F7C50)))
#define CMapLoadable__ReloadBack (reinterpret_cast<void(__thiscall*)(void* ecx)>(Pick<DWORD>(0x0067308F, 0x006FA3B7)))
#define CMapLoadable__TransientLayer_Clear (reinterpret_cast<void(__thiscall*)(void* ecx)>(Pick<DWORD>(0x00670B06, 0x006F7746)))
	// Camera limits and the number of background tiles depend on the screen size
	void ReloadField(void* pStage) {
		if (Field<void*>(pStage, kPropFieldOffset) == nullptr) {
			return;
		}
		CMapLoadable__TransientLayer_Clear(pStage);
		CMapLoadable__RestoreViewRange(pStage);
		CMapLoadable__ReloadBack(pStage);
	}
#pragma endregion

#pragma region Mouse
	// int __thiscall CInputSystem::GetCursorPos(void *this, POINT *pPoint). Without a mouse device it is the position
	// in the window, which is smaller than the screen size if the monitor is too small
	static int(__thiscall* _CInputSystem__GetCursorPos)(void* ecx, POINT* pPoint) = nullptr;
	int __fastcall CInputSystem__GetCursorPos_Hook(void* ecx, void* edx, POINT* pPoint) {
		const int ret = _CInputSystem__GetCursorPos(ecx, pPoint);
		if (ret != 0 && Field<void*>(ecx, kMouseDeviceOffset) == nullptr) {
			Gr2D::WindowToScreen(Field<HWND>(ecx, 0), *pPoint);
		}
		return ret;
	}

	// int __thiscall CInputSystem::SetCursorPos(void *this, int x, int y)
	static int(__thiscall* _CInputSystem__SetCursorPos)(void* ecx, int x, int y) = nullptr;
#define CInputSystem__SetCursorVectorPos (reinterpret_cast<void(__thiscall*)(void* ecx, int x, int y)>(Pick<DWORD>(0x005CEFE7, 0x0063C36A)))
	int __fastcall CInputSystem__SetCursorPos_Hook(void* ecx, void* edx, int x, int y) {
		if (Field<void*>(ecx, kMouseDeviceOffset) != nullptr) {
			return _CInputSystem__SetCursorPos(ecx, x, y);
		}
		x = max(0, min(x, pCurrent->width));
		y = max(0, min(y, pCurrent->height));
		CInputSystem__SetCursorVectorPos(ecx, x, y);
		HWND hWnd = Field<HWND>(ecx, 0);
		POINT point = { x, y };
		Gr2D::ScreenToWindow(hWnd, point);
		return ClientToScreen(hWnd, &point) && SetCursorPos(point.x, point.y);
	}

	// int __thiscall CWndMan::TranslateMessage(void *this, unsigned int *msg, unsigned int *wParam, int *lParam, int *plResult)
	static int(__thiscall* _CWndMan__TranslateMessage)(void* ecx, UINT* msg, WPARAM* wParam, LPARAM* lParam, LRESULT* plResult) = nullptr;
	int __fastcall CWndMan__TranslateMessage_Hook(void* ecx, void* edx, UINT* msg, WPARAM* wParam, LPARAM* lParam, LRESULT* plResult) {
		if (*msg >= WM_MOUSEFIRST && *msg <= WM_MOUSEWHEEL) {
			HWND hWnd = Field<HWND>(ecx, kWindowHandleOffset);
			POINT point = { GET_X_LPARAM(*lParam), GET_Y_LPARAM(*lParam) };
			if (*msg == WM_MOUSEWHEEL) {
				// The only one with a screen position, the client reads all of them as a window position
				ScreenToClient(hWnd, &point);
			}
			Gr2D::WindowToScreen(hWnd, point);
			// The client reads unsigned values
			point.x = max(0, min(point.x, pCurrent->width));
			point.y = max(0, min(point.y, pCurrent->height));
			*lParam = MAKELPARAM(point.x, point.y);
		}
		return _CWndMan__TranslateMessage(ecx, msg, wParam, lParam, plResult);
	}
#pragma endregion

#pragma region Apply
	void Load() {
		if (bLoaded || gConfig == nullptr) {
			return;
		}
		bLoaded = true;
		HKEY hKey = Field<HKEY>(gConfig, kConfigKeyOffset);
		DWORD dwWidth = 0;
		DWORD dwType = 0;
		DWORD dwSize = sizeof(dwWidth);
		if (hKey == nullptr || RegQueryValueExA(hKey, kRegistryName, nullptr, &dwType, (BYTE*)&dwWidth, &dwSize) != ERROR_SUCCESS || dwType != REG_DWORD) {
			return;
		}
		for (int i = 0; i < _countof(kScreenSizes); i++) {
			if ((DWORD)kScreenSizes[i].width == dwWidth) {
				nIndex = i;
			}
		}
	}

	bool SetScreenSize(const ScreenSize& size) {
		if (pCurrent == &size) {
			return true;
		}
		DEBUG(L"SetScreenSize " + std::to_wstring(size.width) + L"x" + std::to_wstring(size.height) + L" from " + std::to_wstring(pCurrent->width));
		if (gGr2D == nullptr || gWndMan == nullptr) {
			DEBUG(L"SetScreenSize: null singleton");
			return false;
		}
		if (!Gr2D::Hook(gGr2D)) {
			DEBUG(L"SetScreenSize: Gr2D::Hook failed");
			return false;
		}
		if (!Gr2D::SetScreenSize(gGr2D, size.width, size.height)) {
			DEBUG(L"SetScreenSize: Gr2D::SetScreenSize failed");
			return false;
		}
		const ScreenSize old = *pCurrent;
		pCurrent = &size;
		nScale = 1;
		Gr2D::SetScale(nScale);
		WriteScreenValues(size.width, size.height);
		DEBUG(L"SetScreenSize: screen values written");
		Field<int>(gWndMan, kWndWidthOffset) = size.width;
		Field<int>(gWndMan, kWndHeightOffset) = size.height;
		ResetOrgWindow();
		DEBUG(L"SetScreenSize: org window reset");
		ResetOrigins();
		DEBUG(L"SetScreenSize: origins reset");
		ResetBarOrigin();
		DEBUG(L"SetScreenSize: bar origin reset");
		if (bLeftAlignedUI) {
			const int nNewOffset = GetLeftAlignedOffset();
			if (!WriteLeftAlignedSites(nNewOffset)) {
				DEBUG(L"SetScreenSize: LeftAlignedUI write failed");
			}
			AdjustLeftAlignedFadeWnds(nLeftOffset - nNewOffset);
			nLeftOffset = nNewOffset;
			DEBUG(L"SetScreenSize: LeftAlignedUI offset=" + std::to_wstring(nLeftOffset));
		}
		QuickSlot::AdjustPosition(gStatusBar);
		if (bLeftAlignedUI && gScreenMsg != nullptr) {
			CUIScreenMsg__AdjustPosition(gScreenMsg);
		}
		RefreshWindows();
		DEBUG(L"SetScreenSize: windows refreshed");
		AdjustBuffs();
		DEBUG(L"SetScreenSize: buffs adjusted");
		if (gInputSystem != nullptr) {
			// Same relative position, the old one may be outside
			CInputSystem__SetCursorVectorPos(gInputSystem, MulDiv(Field<int>(gInputSystem, kCursorXOffset), size.width, old.width),
				MulDiv(Field<int>(gInputSystem, kCursorYOffset), size.height, old.height));
		}
		DEBUG(L"SetScreenSize applied");
		return true;
	}

	bool SetFieldScreenSize(const ScreenSize& size) {
		if (!SetScreenSize(size)) {
			return false;
		}
		ResizeSlideNotice();
		if (pField != nullptr && pField != &size) {
			RelocateWindows(*pField, size);
		}
		pField = &size;
		nFieldScale = nScale;
		return true;
	}

	// void __cdecl set_stage(void *pStage, void *pParam)
	static void(__cdecl* _set_stage)(void* pStage, void* pParam) = nullptr;
	void __cdecl set_stage_Hook(void* pStage, void* pParam) {
		if (pStage != nullptr && !IsKindOf(pStage, kInterStageRTTI)) {
			const bool bField = IsKindOf(pStage, kFieldRTTI);
			static bool bCheckedCenters = false;
			if (!bCheckedCenters) {
				bCheckedCenters = true;
				// TMS121: the deferred check of CheckScreenValues, see the comment there
				DEBUG(L"set_stage centers=" + std::to_wstring(gDialogCenterX) + L"," + std::to_wstring(gNpcDialogCenterX) + L"," + std::to_wstring(gNpcDialogCenterY));
			}
			DEBUG(L"set_stage pStage=" + Int2String((ULONG_PTR)pStage) + L" field=" + std::to_wstring(bField) + L" index=" + std::to_wstring(nIndex) + L" bHooked=" + std::to_wstring(Resolution::IsHooked()));
			Load();
			bPending = false;
			if (gGr2D != nullptr) {
				CreateOrigins();
			}
			// The artwork of login, cash shop and auction is made for 800x600
			if (!(bField ? SetFieldScreenSize(kScreenSizes[nIndex]) : SetScreenSize(kScreenSizes[0]))) {
				DEBUG(L"Unable to change the resolution");
			}
		}
		DEBUG(L"set_stage: calling original");
		_set_stage(pStage, pParam);
		DEBUG(L"set_stage: original returned");
	}

	// void __thiscall CWvsApp::CallUpdate(void *this, int tCurTime)
	static void(__thiscall* _CWvsApp__CallUpdate)(void* ecx, int tCurTime) = nullptr;
	void __fastcall CWvsApp__CallUpdate_Hook(void* ecx, void* edx, int tCurTime) {
		// Not in the combo box event, because the windows are moved
		if (bPending) {
			void* pStage = gStage;
			bPending = false;
			const bool bField = pStage != nullptr && IsKindOf(pStage, kFieldRTTI);
			DEBUG(L"CallUpdate pending: stage=" + Int2String((ULONG_PTR)pStage) + L" field=" + std::to_wstring(bField) + L" nIndex=" + std::to_wstring(nIndex) + L" cur=" + std::to_wstring(pCurrent->width) +
				(bField ? (L" vtable=" + Int2String(*(DWORD*)pStage)) : std::wstring()));
			// The darkness of CField_LimitedView is made only when the player enters, so it waits for the next map
			if (bField && *(DWORD*)pStage != kLimitedViewVTable && pCurrent != &kScreenSizes[nIndex]) {
				if (SetFieldScreenSize(kScreenSizes[nIndex])) {
					ReloadField(pStage);
				}
				else {
					DEBUG(L"Unable to change the resolution");
				}
			}
		}
		CheckOpenedWindows();
		_CWvsApp__CallUpdate(ecx, tCurTime);
	}
#pragma endregion
}

namespace Resolution {
	static bool bHooked = false;

	bool Hook() {
		DEBUG(L"Resolution::Hook version=" + std::to_wstring((int)ClientVersion::Get()));
		dwHoleReturn1 = Pick<DWORD>(0x0057E1FE, 0x005D5E32);
		dwHoleReturn2 = Pick<DWORD>(0x0057E390, 0x005D5FC4);
		dwHoleReturn3 = Pick<DWORD>(0x0057E4D7, 0x005D610B);
		if (!CheckScreenValues()) {
			DEBUG(L"Unable to match the screen size values of the client");
			return false;
		}
		const BYTE positionCode[] = { 0x8B, 0x44, 0x24, 0x04, 0x8B, 0x94, 0x81, 0x20, 0x01, 0x00, 0x00 };
		const BYTE positionTextCode[] = { 0x55, 0x8B, 0xEC, 0x83, 0x7D, 0x08, 0x06 };
		// TMS121 merged GetUIWndPos and GetUIWndPosText into one function with the text signature
		if (IsV121()) {
			if (memcmp((void*)0x004C21B6, positionTextCode, sizeof(positionTextCode)) != 0) {
				DEBUG(L"Resolution: position code mismatch");
				return false;
			}
		}
		else {
			if (memcmp((void*)0x004A693C, positionCode, sizeof(positionCode)) != 0 ||
				memcmp((void*)0x004A696C, positionTextCode, sizeof(positionTextCode)) != 0) {
				DEBUG(L"Resolution: position code mismatch");
				return false;
			}
		}
		if (!UnprotectScreenValues()) {
			DEBUG(L"Resolution: UnprotectScreenValues failed");
			return false;
		}
		if (!PatchSpecialFields()) {
			DEBUG(L"Resolution: PatchSpecialFields failed");
			return false;
		}
		if (!RedirectOrigins()) {
			DEBUG(L"Resolution: RedirectOrigins failed");
			return false;
		}
		DEBUG(L"Resolution: code patched");
		SADDR(&_set_stage, Pick<DWORD>(0x0077CE89, 0x00844D89));
		SADDR(&_CWvsApp__CallUpdate, Pick<DWORD>(0x00A143D4, 0x00B8812D));
		SADDR(&_CWndMan__TranslateMessage, Pick<DWORD>(0x00A0327E, 0x00B743E0));
		SADDR(&_CInputSystem__SetCursorPos, Pick<DWORD>(0x005CF7AD, 0x0063CB45));
		SADDR(&_CInputSystem__GetCursorPos, Pick<DWORD>(0x005CF2AE, 0x0063C638));
		SADDR(&_CUIStatusBar__ctor, Pick<DWORD>(0x008E090C, 0x00A116FD));
		SADDR(&_CWnd__CreateWnd, Pick<DWORD>(0x009FA403, 0x00B69B90));
		SADDR(&_CSlideNotice__SetText, Pick<DWORD>(0x007E32E7, 0x008D0F38));
		if (IsV121()) {
			SADDR(&_CConfig__GetUIWndPos121, 0x004C21B6);
		}
		else {
			SADDR(&_CConfig__GetUIWndPos, 0x004A693C);
			SADDR(&_CConfig__GetUIWndPosText, 0x004A696C);
		}
		bool bResult = true;
		auto Hook = [&bResult](auto** ppFunc, void* pDetour, const wchar_t* name) {
			const bool bOk = SHOOK(true, ppFunc, pDetour) != FALSE;
			if (!bOk) {
				DEBUG(std::wstring(L"Resolution: SHOOK failed ") + name);
			}
			bResult = bResult && bOk;
		};
		Hook(&_set_stage, set_stage_Hook, L"set_stage");
		Hook(&_CUIStatusBar__ctor, CUIStatusBar__ctor_Hook, L"CUIStatusBar::ctor");
		Hook(&_CWnd__CreateWnd, CWnd__CreateWnd_Hook, L"CWnd::CreateWnd");
		Hook(&_CSlideNotice__SetText, CSlideNotice__SetText_Hook, L"CSlideNotice::SetText");
		Hook(&_CWvsApp__CallUpdate, CWvsApp__CallUpdate_Hook, L"CWvsApp::CallUpdate");
		Hook(&_CWndMan__TranslateMessage, CWndMan__TranslateMessage_Hook, L"CWndMan::TranslateMessage");
		Hook(&_CInputSystem__SetCursorPos, CInputSystem__SetCursorPos_Hook, L"CInputSystem::SetCursorPos");
		Hook(&_CInputSystem__GetCursorPos, CInputSystem__GetCursorPos_Hook, L"CInputSystem::GetCursorPos");
		if (IsV121()) {
			Hook(&_CConfig__GetUIWndPos121, CConfig__GetUIWndPos121_Hook, L"CConfig::GetUIWndPos121");
		}
		else {
			Hook(&_CConfig__GetUIWndPos, CConfig__GetUIWndPos_Hook, L"CConfig::GetUIWndPos");
			Hook(&_CConfig__GetUIWndPosText, CConfig__GetUIWndPosText_Hook, L"CConfig::GetUIWndPosText");
		}
		if (!InitLeftAlignedUI()) {
			DEBUG(L"Unable to enable LeftAlignedUI");
		}
		bHooked = bResult;
		DEBUG(L"Resolution: hooked=" + std::to_wstring(bHooked));
		return bHooked;
	}

	bool IsHooked() {
		return bHooked;
	}

	int GetCount() {
		return _countof(kScreenSizes);
	}

	const char* GetName(int index) {
		return kScreenSizes[index].name;
	}

	int GetIndex() {
		Load();
		return nIndex;
	}

	int GetWidth() {
		return pCurrent->width;
	}

	int GetHeight() {
		return pCurrent->height;
	}

	int GetScale() {
		return nScale;
	}

	int GetUiWidth() {
		return pCurrent->width / nScale;
	}

	int GetUiHeight() {
		return pCurrent->height / nScale;
	}

	int GetWindowAreaWidth() {
		return GetWindowArea(*pCurrent, nScale).width;
	}

	int GetWindowAreaHeight() {
		return GetWindowArea(*pCurrent, nScale).height;
	}

	void Select(int index) {
		DEBUG(L"Resolution::Select index=" + std::to_wstring(index) + L" nIndex=" + std::to_wstring(nIndex));
		if (index < 0 || index >= GetCount() || index == nIndex) {
			return;
		}
		nIndex = index;
		bPending = true;
	}

	void Save() {
		HKEY hKey = gConfig == nullptr ? nullptr : Field<HKEY>(gConfig, kConfigKeyOffset);
		const DWORD dwWidth = kScreenSizes[nIndex].width;
		if (hKey == nullptr || RegSetValueExA(hKey, kRegistryName, 0, REG_DWORD, (const BYTE*)&dwWidth, sizeof(dwWidth)) != ERROR_SUCCESS) {
			DEBUG(L"Unable to save the resolution");
		}
	}
}
