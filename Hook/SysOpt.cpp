#include "pch.h"
#include "DamageNumber.h"
#include "Resolution.h"
#include "ResMan.h"
#include "SkillEffect.h"
#include "SysOpt.h"
#include "Resources/ClientVersion.h"

namespace {
	// UI2.wz, the original one is UI/UIWindow.img/SysOpt/backgrnd
	const wchar_t* const kBackgroundPath = L"UI/UIWindowNew.img/SysOpt/backgrnd";
	// The new background has 4 more rows of 30 pixels
	const DWORD kButtonY = 0x136;
	const DWORD kNewButtonY = kButtonY + 120 + 1; // One pixel lower than in the original window

	// Same column and size as the other two combo boxes, 30 pixels below monster info
	const int kComboX = 0x43;
	const int kComboY = 0x116 + 30;
	const int kComboWidth = 0xAF;
	const int kComboHeight = 0x12;
	const DWORD kComboID = 0x3F3; // The client uses 0x3E8 - 0x3F2
	const DWORD kComboChanged = 0x258;

	// Opacity of skill effects, below the combo box. Same column and length as the HP warning
	const int kSliderX = 0x63;
	const int kSliderLength = 0x93;
	const DWORD kSliderMoved = 0x2BC;
	const int kSliderStep = 5; // Percent
	const int kSliderRange = 100 / kSliderStep + 1;
	struct SliderRow {
		DWORD nID;
		int y;
	};
	const SliderRow kSliders[SkillEffect::kOwnerCount] = { { 0x3F4, 0x154 }, { 0x3F5, 0x172 } };

	// Check boxes for damage numbers, in the last row. The field is 28 pixels high and starts at kDamageFieldY,
	// the box and the text are both 12, so 8 pixels are left above and below them.
	// 24 pixels are between the two options, and their middle is the middle of a slider above at 50%
	const int kDamageFieldY = 0x188;
	const int kDamageFieldHeight = 28;
	const int kCheckBoxSize = 12;
	const int kCheckBoxLeft = 2; // Inside of the control
	const int kCheckBoxTop = 1;
	const int kDamageBoxY = kDamageFieldY + (kDamageFieldHeight - kCheckBoxSize) / 2;
	const int kLabelLeft = 20; // From the box
	const int kLabelLength = 4;
	const int kLabelSize = 12;
	const int kDamageGap = 24;
	const int kDamageWidth = kLabelLeft + kLabelLength * kLabelSize;
	const int kDamageInkWidth = kDamageWidth * 2 + kDamageGap - 1; // The last column of the text is empty
	const int kDamageX = kSliderX + kSliderLength / 2 - kDamageInkWidth / 2;
	const DWORD kCheckChanged = 0xC8;
	struct CheckRow {
		DWORD nID;
		int x; // Of the box
		BYTE label[kLabelLength]; // Index in kLabelGlyphs
	};
	const CheckRow kChecks[DamageNumber::kOwnerCount] = {
		{ 0x3F6, kDamageX, { 0, 2, 3, 4 } },
		{ 0x3F7, kDamageX + kDamageWidth + kDamageGap, { 1, 2, 3, 4 } },
	};
	// The pixels of U+500B, U+4ED6, U+4EBA, U+50B7 and U+5BB3, in the same font as the digits below
	const WORD kLabelGlyphs[][kLabelSize] = {
		{ 0x100, 0x1FE, 0x292, 0x292, 0x6BA, 0xA92, 0x2BA, 0x2AA, 0x2BA, 0x282, 0x2FE, 0x282 },
		{ 0x110, 0x110, 0x256, 0x25A, 0x672, 0xAD2, 0x252, 0x256, 0x250, 0x242, 0x242, 0x23E },
		{ 0x040, 0x040, 0x040, 0x040, 0x040, 0x0A0, 0x0A0, 0x110, 0x110, 0x208, 0x404, 0x802 },
		{ 0x140, 0x17E, 0x280, 0x27C, 0x644, 0xA7C, 0x244, 0x2FE, 0x240, 0x27E, 0x2AA, 0x256 },
		{ 0x040, 0xFFE, 0x842, 0x7FC, 0x040, 0x7FC, 0x040, 0xFFE, 0x040, 0x7FC, 0x404, 0x7FC },
	};

	// The text is SimSun, 12 pixels high and not smoothed. These are the pixels of its glyphs without the
	// 2 empty rows above and below, so nothing is loaded and the result doesn't depend on Windows
	const int kGlyphWidth = 6;
	const int kGlyphHeight = 8;
	const int kGlyphPercent = 10;
	const BYTE kGlyphs[][kGlyphHeight] = {
		{ 0x1C, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x1C },
		{ 0x08, 0x18, 0x08, 0x08, 0x08, 0x08, 0x08, 0x1C },
		{ 0x1C, 0x22, 0x22, 0x04, 0x08, 0x10, 0x20, 0x3E },
		{ 0x1C, 0x22, 0x02, 0x0C, 0x02, 0x02, 0x22, 0x1C },
		{ 0x04, 0x0C, 0x0C, 0x14, 0x24, 0x3E, 0x04, 0x0E },
		{ 0x3E, 0x20, 0x20, 0x3C, 0x22, 0x02, 0x22, 0x1C },
		{ 0x0C, 0x12, 0x20, 0x2C, 0x32, 0x22, 0x22, 0x1C },
		{ 0x1E, 0x02, 0x04, 0x04, 0x08, 0x08, 0x08, 0x08 },
		{ 0x1C, 0x22, 0x22, 0x1C, 0x22, 0x22, 0x22, 0x1C },
		{ 0x1C, 0x22, 0x22, 0x26, 0x1A, 0x02, 0x24, 0x18 },
		{ 0x12, 0x2A, 0x2C, 0x2A, 0x1D, 0x0D, 0x15, 0x12 },
	};
	const DWORD kTextColor = 0xFF224466;
	// "0%" and "100%" line up with the text of the HP warning in the background
	const int kMinTextX = 71;
	const int kMaxTextRight = 277;
	const int kTextY = 2; // From the top of the slider

	// CCtrlSlider
	const size_t kSliderObjectSize = 0x64;
	const size_t kDrawRectangleIndex = 35; // IWzCanvas, the same in both versions
	// CCtrlCheckBox
	const size_t kCheckObjectSize = 0x6C;
	// CCtrlComboBox
	const size_t kComboObjectSize = 0x108;
	const size_t kComboSelectOffset = 0x68; // m_nSelect, the same in both versions

	// The client addresses and CWnd field offsets that differ per version; the code below is shared
	struct SysAddresses {
		ULONG_PTR dwDrawSlot; // CWnd::Draw in the vtable of CUISysOpt
		ULONG_PTR dwDraw; // CWnd::Draw
		size_t nCreateCtrlIndex; // The CreateCtrl slot of a control
		size_t nBackgroundOffset; // CWnd
		size_t nBackgroundOriginOffset; // CWnd
		ULONG_PTR dwCreateDlgCall; // In CUISysOpt::CUISysOpt
		ULONG_PTR dwButtonYAddress; // In CUISysOpt::OnCreate
		ULONG_PTR dwAllocator;
		ULONG_PTR dwOnCreate;
		ULONG_PTR dwOnChildNotify;
		ULONG_PTR dwSetRet;
		ULONG_PTR dwDtor;
		ULONG_PTR dwZAllocExAlloc;
		ULONG_PTR dwComboAssign;
		ULONG_PTR dwComboRelease;
		ULONG_PTR dwComboParamCtor;
		ULONG_PTR dwComboParamDtorFont;
		ULONG_PTR dwComboCtor;
		ULONG_PTR dwComboAddItem;
		ULONG_PTR dwComboSetSelect;
		ULONG_PTR dwSliderAssign;
		ULONG_PTR dwSliderRelease;
		ULONG_PTR dwSliderCtor;
		ULONG_PTR dwSliderSetRange;
		ULONG_PTR dwSliderSetPos;
		ULONG_PTR dwCheckAssign;
		ULONG_PTR dwCheckRelease;
		ULONG_PTR dwCheckParamCtor;
		ULONG_PTR dwCheckParamDtor;
		ULONG_PTR dwCheckCtor;
		ULONG_PTR dwCheckSetChecked;
		ULONG_PTR dwGetCanvas;
		ULONG_PTR dwInvalidateRect;
		ULONG_PTR dwCreateWnd;
		ULONG_PTR dwCanvasGetWidth; // TMS113 thunk; TMS121 uses the vtable slot
		ULONG_PTR dwCanvasGetHeight;
	};
	const SysAddresses kSys113 = {
		0x00B1F620, 0x009FC421, 8, 0x60, 0x38,
		0x00800221, 0x009B4A50, 0x00BF5D00,
		0x009B45FC, 0x009B4CDE, 0x009B4D90, 0x00800266,
		0x00402D35, 0x00474A9F, 0x00474C92, 0x004715C1, 0x004030AF, 0x004D14D0, 0x004D4091, 0x004D4640,
		0x009BA41B, 0x008020D9, 0x004E8BFD, 0x004E9C3D, 0x004E9C07,
		0x00474AED, 0x00474CA8, 0x0046BAA3, 0x0046CFE9, 0x0046BB3B, 0x004CE6E5,
		0x00427A28, 0x009FC3E8, 0x009FA403, 0x0040A090, 0x0040A0B7,
	};
	const SysAddresses kSys121 = {
		0x00CB5910, 0x00B6BC10, 9, 0x78, 0x40,
		0x008F4DD7, 0x00B10A7D, 0x00DA9B80,
		0x00B10620, 0x00B10D11, 0x00B10DC3, 0x008F4E1C,
		0x004030BB, 0x0048A95B, 0x0048AE45, 0x004872AF, 0x004033EA, 0x004F2A6C, 0x004F565A, 0x004F5C0B,
		0x00B172E7, 0x008F72F2, 0x0050C552, 0x0050D592, 0x0050D55C,
		0x0048A9A9, 0x0048AE5B, 0x0047F80D, 0x00480D6E, 0x0047F8A5, 0x004EF7B9,
		0x0042B727, 0x00B6BBD7, 0x00B69B90, 0, 0,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const SysAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kSys121 : kSys113;
	}

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	// The client's ZRef, the object is at the second pointer
	struct CtrlRef {
		void* pUnused;
		void* pCtrl;
	};

	struct SliderParam {
		DWORD nType;
		DWORD dwColor;
	};

	struct ComboParam {
		DWORD data[0x15]; // The last member is a string; TMS121's CREATEPARAM is larger
	};

	struct CheckParam {
		int bAcceptFocus;
		DWORD dwBackColor;
		DWORD data[5];
		int nWidth;
		int nHeight;
		DWORD data2[2];
	};

	// All set in Hook() from Addresses()
	static void*(__thiscall* ZAllocEx__Alloc)(void* ecx, size_t size) = nullptr;
	static void*(__thiscall* ZRef__Assign)(void* ecx, void* pCombo) = nullptr;
	static void(__thiscall* ZRef__Release)(void* ecx) = nullptr;
	static void*(__thiscall* ComboParam__ctor)(void* ecx) = nullptr;
	static void(__thiscall* ComboParam__dtorFont)(void* ecx) = nullptr;
	static void*(__thiscall* CCtrlComboBox__ctor)(void* ecx) = nullptr;
	static void(__thiscall* CCtrlComboBox__AddItem)(void* ecx, const char* text, DWORD data) = nullptr;
	static void(__thiscall* CCtrlComboBox__SetSelect)(void* ecx, int index) = nullptr;
	static void*(__thiscall* SliderRef__Assign)(void* ecx, void* pSlider) = nullptr;
	static void(__thiscall* SliderRef__Release)(void* ecx) = nullptr;
	static void*(__thiscall* CCtrlSlider__ctor)(void* ecx) = nullptr;
	static void(__thiscall* CCtrlSlider__SetRange)(void* ecx, int range) = nullptr;
	static void(__thiscall* CCtrlSlider__SetPos)(void* ecx, int pos) = nullptr;
	static void*(__thiscall* CheckRef__Assign)(void* ecx, void* pCheck) = nullptr;
	static void(__thiscall* CheckRef__Release)(void* ecx) = nullptr;
	static void*(__thiscall* CheckParam__ctor)(void* ecx) = nullptr;
	static void(__thiscall* CheckParam__dtor)(void* ecx) = nullptr;
	static void*(__thiscall* CCtrlCheckBox__ctor)(void* ecx) = nullptr;
	static void(__thiscall* CCtrlCheckBox__SetChecked)(void* ecx, int bChecked) = nullptr;
	static IUnknown**(__thiscall* CWnd__GetCanvas)(void* ecx, IUnknown** result) = nullptr;
	static void(__thiscall* CWnd__InvalidateRect)(void* ecx, const RECT* pRect) = nullptr;
	static void(__thiscall* CWnd__CreateWnd)(void* ecx, int x, int y, int w, int h, int z, int bScreenCoord, void* pData, int bSetFocus) = nullptr;
	static int(__thiscall* IWzCanvas__get_width)(void* ecx) = nullptr;
	static int(__thiscall* IWzCanvas__get_height)(void* ecx) = nullptr;

	// TMS113 has thunk functions for the canvas size; TMS121 goes through the IWzCanvas vtable (slots 16 and 18)
	int GetCanvasWidth(IUnknown* pCanvas) {
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			typedef int(__stdcall* Get_t)(IUnknown* pThis, int* pValue);
			int nValue = 0;
			(*(Get_t**)pCanvas)[16](pCanvas, &nValue);
			return nValue;
		}
		return IWzCanvas__get_width(pCanvas);
	}
	int GetCanvasHeight(IUnknown* pCanvas) {
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			typedef int(__stdcall* Get_t)(IUnknown* pThis, int* pValue);
			int nValue = 0;
			(*(Get_t**)pCanvas)[18](pCanvas, &nValue);
			return nValue;
		}
		return IWzCanvas__get_height(pCanvas);
	}

	// Loaded on first use and kept for the whole session, so opening the window again never reads the
	// wz files. Never released, because the client's COM DLLs are unloaded before this one at exit
	static IUnknown* pBackground = nullptr;
	static bool bBackgroundLoaded = false;

	// Only one system option window can be open, it is modal
	static CtrlRef combo = {};
	static int nOldIndex = 0;
	static CtrlRef sliders[SkillEffect::kOwnerCount] = {};
	static int nOldOpacity[SkillEffect::kOwnerCount] = {};
	static bool bSkillEffect = false;
	static CtrlRef checks[DamageNumber::kOwnerCount] = {};
	static bool bOldVisible[DamageNumber::kOwnerCount] = {};
	static bool bDamageNumber = false;

	IUnknown* GetBackground() {
		if (bBackgroundLoaded) {
			return pBackground;
		}
		bBackgroundLoaded = true;
		pBackground = ResMan::GetCanvas(kBackgroundPath).Detach();
		if (pBackground == nullptr) {
			DEBUG(L"Unable to load UIWindowNew.img/SysOpt/backgrnd, keep the original system option window");
		}
		return pBackground;
	}

	bool WriteCodeInt(ULONG_PTR uAddress, DWORD value) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)uAddress, sizeof(DWORD), PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)uAddress = value;
		VirtualProtect((void*)uAddress, sizeof(DWORD), dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)uAddress, sizeof(DWORD));
		return true;
	}

	// void __thiscall CDialog::CreateDlg(void *this, const wchar_t *sBackground, int bScreenCoord, void *pData[, int])
	void(__thiscall* _CDialog__CreateDlg)(void* ecx, const wchar_t* path, int bScreenCoord, void* pData) = nullptr;
	void(__thiscall* _CDialog__CreateDlg121)(void* ecx, const wchar_t* path, int bScreenCoord, void* pData, int a4) = nullptr;

	// Returns false when the original background must be kept
	bool ReplaceBackground(void* ecx, int bScreenCoord, void* pData) {
		IUnknown* pCanvas = GetBackground();
		// CUISysOpt::OnCreate is called by CWnd::CreateWnd and places the buttons
		if (pCanvas == nullptr || !WriteCodeInt(Addresses().dwButtonYAddress, kNewButtonY)) {
			return false;
		}
		IUnknown*& pOld = Field<IUnknown*>(ecx, Addresses().nBackgroundOffset);
		pCanvas->AddRef();
		if (pOld != nullptr) {
			pOld->Release();
		}
		pOld = pCanvas;
		Field<int>(ecx, Addresses().nBackgroundOriginOffset) = 0;
		Field<int>(ecx, Addresses().nBackgroundOriginOffset + sizeof(int)) = 0;
		const int width = GetCanvasWidth(pCanvas);
		const int height = GetCanvasHeight(pCanvas);
		CWnd__CreateWnd(ecx, (Resolution::GetWindowAreaWidth() - width) / 2, (Resolution::GetWindowAreaHeight() - height) / 2,
			width, height, 10, bScreenCoord, pData, TRUE);
		return true;
	}

	void __fastcall CUISysOpt__CreateDlg_Hook(void* ecx, void* edx, const wchar_t* path, int bScreenCoord, void* pData) {
		if (!ReplaceBackground(ecx, bScreenCoord, pData)) {
			_CDialog__CreateDlg(ecx, path, bScreenCoord, pData);
		}
	}

	// TMS121's CreateDlg takes one more argument
	void __fastcall CUISysOpt__CreateDlg_Hook121(void* ecx, void* edx, const wchar_t* path, int bScreenCoord, void* pData, int a4) {
		if (!ReplaceBackground(ecx, bScreenCoord, pData)) {
			_CDialog__CreateDlg121(ecx, path, bScreenCoord, pData, a4);
		}
	}

	bool HasNewRows(void* pSysOpt) {
		return pBackground != nullptr && Field<IUnknown*>(pSysOpt, Addresses().nBackgroundOffset) == pBackground;
	}

	void CreateSliders(void* pSysOpt) {
		for (int i = 0; i < SkillEffect::kOwnerCount; i++) {
			const int nOpacity = SkillEffect::GetOpacity((SkillEffect::Owner)i);
			nOldOpacity[i] = nOpacity;
			void* pSlider = ZAllocEx__Alloc((void*)Addresses().dwAllocator, kSliderObjectSize);
			if (pSlider == nullptr) {
				continue;
			}
			SliderRef__Assign(&sliders[i], CCtrlSlider__ctor(pSlider));
			SliderParam param = { 1, 0x00FFFFFF }; // Same as the other sliders
			typedef void(__thiscall* CreateCtrl_t)(void* ecx, void* pParent, DWORD nID, int x, int y, int length, void* pParam);
			(*(CreateCtrl_t**)pSlider)[Addresses().nCreateCtrlIndex](pSlider, pSysOpt, kSliders[i].nID, kSliderX, kSliders[i].y, kSliderLength, &param);
			CCtrlSlider__SetRange(pSlider, kSliderRange);
			CCtrlSlider__SetPos(pSlider, nOpacity / kSliderStep);
		}
	}

	void CreateCheckBoxes(void* pSysOpt) {
		for (int i = 0; i < DamageNumber::kOwnerCount; i++) {
			const bool bVisible = DamageNumber::IsVisible((DamageNumber::Owner)i);
			bOldVisible[i] = bVisible;
			void* pCheck = ZAllocEx__Alloc((void*)Addresses().dwAllocator, kCheckObjectSize);
			if (pCheck == nullptr) {
				continue;
			}
			CheckRef__Assign(&checks[i], CCtrlCheckBox__ctor(pCheck));

			CheckParam param;
			CheckParam__ctor(&param);
			param.dwBackColor = 0; // The text is in the parent window, below the control
			param.nWidth = kCheckBoxLeft + kDamageWidth; // A click on the text counts too
			param.nHeight = kCheckBoxTop + kCheckBoxSize + kCheckBoxTop;
			typedef void(__thiscall* CreateCtrl_t)(void* ecx, void* pParent, DWORD nID, int x, int y, void* pParam);
			(*(CreateCtrl_t**)pCheck)[Addresses().nCreateCtrlIndex](pCheck, pSysOpt, kChecks[i].nID, kChecks[i].x - kCheckBoxLeft, kDamageBoxY - kCheckBoxTop, &param);
			CheckParam__dtor(&param);
			CCtrlCheckBox__SetChecked(pCheck, bVisible);
		}
	}

	// The highest of the width bits is the left pixel
	void DrawGlyphRow(IUnknown* pCanvas, int x, int y, DWORD bits, int width) {
		typedef HRESULT(__stdcall* DrawRectangle_t)(IUnknown* pThis, int x, int y, int w, int h, DWORD color);
		DrawRectangle_t DrawRectangle = (*(DrawRectangle_t**)pCanvas)[kDrawRectangleIndex];
		for (int left = 0; left < width; left++) {
			int right = left;
			while (right < width && (bits & (1 << (width - 1 - right)))) {
				right++;
			}
			if (right > left) {
				DrawRectangle(pCanvas, x + left, y, right - left, 1, kTextColor);
				left = right;
			}
		}
	}

	void DrawLabel(IUnknown* pCanvas, const CheckRow& check) {
		for (int i = 0; i < kLabelLength; i++) {
			for (int row = 0; row < kLabelSize; row++) {
				DrawGlyphRow(pCanvas, check.x + kLabelLeft + i * kLabelSize, kDamageBoxY + row, kLabelGlyphs[check.label[i]][row], kLabelSize);
			}
		}
	}

	int GetPercentWidth(int percent) {
		return kGlyphWidth * (percent >= 100 ? 4 : percent >= 10 ? 3 : 2);
	}

	void DrawPercent(IUnknown* pCanvas, int x, int y, int percent) {
		int glyphs[4];
		int count = 0;
		if (percent >= 100) {
			glyphs[count++] = percent / 100;
		}
		if (percent >= 10) {
			glyphs[count++] = percent / 10 % 10;
		}
		glyphs[count++] = percent % 10;
		glyphs[count++] = kGlyphPercent;

		for (int i = 0; i < count; i++, x += kGlyphWidth) {
			for (int row = 0; row < kGlyphHeight; row++) {
				DrawGlyphRow(pCanvas, x, y + row, kGlyphs[glyphs[i]][row], kGlyphWidth);
			}
		}
	}

	// TMS113 void __thiscall CWnd::Draw(void *this, const RECT *pRect), the controls are drawn after it
	void(__thiscall* _CWnd__Draw)(void* ecx, const RECT* pRect) = nullptr;
	void __fastcall CUISysOpt__Draw_Hook(void* ecx, void* edx, const RECT* pRect) {
		_CWnd__Draw(ecx, pRect);
		if (!HasNewRows(ecx)) {
			return;
		}
		IUnknown* pCanvas = nullptr;
		CWnd__GetCanvas(ecx, &pCanvas);
		if (pCanvas == nullptr) {
			return;
		}
		for (int i = 0; bSkillEffect && i < SkillEffect::kOwnerCount; i++) {
			const int nOpacity = SkillEffect::GetOpacity((SkillEffect::Owner)i);
			const int y = kSliders[i].y + kTextY;
			DrawPercent(pCanvas, kMinTextX, y, 0);
			DrawPercent(pCanvas, kMaxTextRight - GetPercentWidth(nOpacity), y, nOpacity);
		}
		for (int i = 0; bDamageNumber && i < DamageNumber::kOwnerCount; i++) {
			DrawLabel(pCanvas, kChecks[i]);
		}
		pCanvas->Release();
	}

	// TMS113 void __thiscall CUISysOpt::OnCreate(void *this, void *pData)
	void(__thiscall* _CUISysOpt__OnCreate)(void* ecx, void* pData) = nullptr;
	void __fastcall CUISysOpt__OnCreate_Hook(void* ecx, void* edx, void* pData) {
		_CUISysOpt__OnCreate(ecx, pData);
		// The original background doesn't have the new rows
		if (!HasNewRows(ecx)) {
			return;
		}
		if (bSkillEffect) {
			CreateSliders(ecx);
		}
		if (bDamageNumber) {
			CreateCheckBoxes(ecx);
		}
		if (!Resolution::IsHooked()) {
			return; // The combo box would do nothing
		}
		void* pCombo = ZAllocEx__Alloc((void*)Addresses().dwAllocator, kComboObjectSize);
		if (pCombo == nullptr) {
			return;
		}
		ZRef__Assign(&combo, CCtrlComboBox__ctor(pCombo));

		ComboParam param;
		ComboParam__ctor(&param); // The default colors are the ones of the other two combo boxes
		typedef void(__thiscall* CreateCtrl_t)(void* ecx, void* pParent, DWORD nID, int nType, int x, int y, int w, int h, void* pParam);
		(*(CreateCtrl_t**)pCombo)[Addresses().nCreateCtrlIndex](pCombo, ecx, kComboID, 0, kComboX, kComboY, kComboWidth, kComboHeight, &param);
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			// The last member is a string there instead of a font
			ComboParam__dtorFont(&param.data[0x12]);
		}
		else {
			void* pFont = (void*)param.data[0x12];
			if (pFont != nullptr) {
				ComboParam__dtorFont(pFont);
			}
		}

		for (int i = 0; i < Resolution::GetCount(); i++) {
			CCtrlComboBox__AddItem(pCombo, Resolution::GetName(i), i);
		}
		nOldIndex = Resolution::GetIndex();
		CCtrlComboBox__SetSelect(pCombo, nOldIndex);
		DEBUG(L"SysOpt combo created count=" + std::to_wstring(Resolution::GetCount()) + L" oldIndex=" + std::to_wstring(nOldIndex));
	}

	// TMS113 void __thiscall CUISysOpt::OnChildNotify(void *this, unsigned int nId, unsigned int param1, unsigned int param2)
	void(__thiscall* _CUISysOpt__OnChildNotify)(void* ecx, DWORD nID, DWORD param1, DWORD param2) = nullptr;
	void __fastcall CUISysOpt__OnChildNotify_Hook(void* ecx, void* edx, DWORD nID, DWORD param1, DWORD param2) {
		if (nID == kComboID) {
			DEBUG(L"SysOpt notify combo param1=" + std::to_wstring(param1) + L" param2=" + std::to_wstring(param2) + L" select=" + std::to_wstring(combo.pCtrl != nullptr ? Field<int>(combo.pCtrl, kComboSelectOffset) : -1));
			if (param1 == kComboChanged && combo.pCtrl != nullptr) {
				Resolution::Select(Field<int>(combo.pCtrl, kComboSelectOffset));
			}
			return;
		}
		for (int i = 0; i < SkillEffect::kOwnerCount; i++) {
			if (nID != kSliders[i].nID) {
				continue;
			}
			if (param1 == kSliderMoved) {
				SkillEffect::SetOpacity((SkillEffect::Owner)i, (int)param2 * kSliderStep);
				// The slider only draws its own rectangle again
				const int y = kSliders[i].y + kTextY;
				const RECT rect = { kMaxTextRight - GetPercentWidth(100), y, kMaxTextRight, y + kGlyphHeight };
				CWnd__InvalidateRect(ecx, &rect);
			}
			return;
		}
		for (int i = 0; i < DamageNumber::kOwnerCount; i++) {
			if (nID != kChecks[i].nID) {
				continue;
			}
			if (param1 == kCheckChanged) {
				DamageNumber::SetVisible((DamageNumber::Owner)i, param2 != 0);
			}
			return;
		}
		_CUISysOpt__OnChildNotify(ecx, nID, param1, param2);
	}

	// TMS113 void __thiscall CUISysOpt::SetRet(void *this, int nRet)
	void(__thiscall* _CUISysOpt__SetRet)(void* ecx, int nRet) = nullptr;
	void __fastcall CUISysOpt__SetRet_Hook(void* ecx, void* edx, int nRet) {
		if (combo.pCtrl != nullptr) {
			if (nRet == 1) {
				Resolution::Save();
			}
			else {
				Resolution::Select(nOldIndex); // Cancel restores every option
			}
		}
		for (int i = 0; i < SkillEffect::kOwnerCount; i++) {
			if (nRet != 1 && sliders[i].pCtrl != nullptr) {
				SkillEffect::SetOpacity((SkillEffect::Owner)i, nOldOpacity[i]);
			}
		}
		if (nRet == 1 && bSkillEffect) {
			SkillEffect::Save();
		}
		for (int i = 0; i < DamageNumber::kOwnerCount; i++) {
			if (nRet != 1 && checks[i].pCtrl != nullptr) {
				DamageNumber::SetVisible((DamageNumber::Owner)i, bOldVisible[i]);
			}
		}
		if (nRet == 1 && bDamageNumber) {
			DamageNumber::Save();
		}
		_CUISysOpt__SetRet(ecx, nRet);
	}

	// TMS113 void __thiscall CUISysOpt::~CUISysOpt(void *this)
	void(__thiscall* _CUISysOpt__dtor)(void* ecx) = nullptr;
	void __fastcall CUISysOpt__dtor_Hook(void* ecx, void* edx) {
		ZRef__Release(&combo);
		for (CtrlRef& slider : sliders) {
			SliderRef__Release(&slider);
		}
		for (CtrlRef& check : checks) {
			CheckRef__Release(&check);
		}
		_CUISysOpt__dtor(ecx);
	}

	// The texts of both features are drawn by the same hook
	bool HookDraw() {
		const SysAddresses& a = Addresses();
		if (*(const DWORD*)a.dwDrawSlot == (DWORD)CUISysOpt__Draw_Hook) {
			return true;
		}
		if (*(const DWORD*)a.dwDrawSlot != a.dwDraw) {
			return false;
		}
		SADDR(&_CWnd__Draw, a.dwDraw);
		return WriteCodeInt(a.dwDrawSlot, (DWORD)CUISysOpt__Draw_Hook);
	}
}

namespace SysOpt {
	bool Hook() {
		// Resolution::Hook has already checked the client version
		const SysAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		const BYTE* pCall = (const BYTE*)a.dwCreateDlgCall;
		DEBUG(L"SysOpt::Hook callOp=" + std::to_wstring((int)pCall[0]) + L" buttonY=" + std::to_wstring(*(const DWORD*)a.dwButtonYAddress) + L" expect=" + std::to_wstring(kButtonY));
		if (pCall[0] != 0xE8 || *(const DWORD*)a.dwButtonYAddress != kButtonY) {
			DEBUG(L"Unable to find CUISysOpt");
			return false;
		}
		ZAllocEx__Alloc = reinterpret_cast<void*(__thiscall*)(void* ecx, size_t size)>(a.dwZAllocExAlloc);
		ZRef__Assign = reinterpret_cast<void*(__thiscall*)(void* ecx, void* pCombo)>(a.dwComboAssign);
		ZRef__Release = reinterpret_cast<void(__thiscall*)(void* ecx)>(a.dwComboRelease);
		ComboParam__ctor = reinterpret_cast<void*(__thiscall*)(void* ecx)>(a.dwComboParamCtor);
		ComboParam__dtorFont = reinterpret_cast<void(__thiscall*)(void* ecx)>(a.dwComboParamDtorFont);
		CCtrlComboBox__ctor = reinterpret_cast<void*(__thiscall*)(void* ecx)>(a.dwComboCtor);
		CCtrlComboBox__AddItem = reinterpret_cast<void(__thiscall*)(void* ecx, const char* text, DWORD data)>(a.dwComboAddItem);
		CCtrlComboBox__SetSelect = reinterpret_cast<void(__thiscall*)(void* ecx, int index)>(a.dwComboSetSelect);
		SliderRef__Assign = reinterpret_cast<void*(__thiscall*)(void* ecx, void* pSlider)>(a.dwSliderAssign);
		SliderRef__Release = reinterpret_cast<void(__thiscall*)(void* ecx)>(a.dwSliderRelease);
		CCtrlSlider__ctor = reinterpret_cast<void*(__thiscall*)(void* ecx)>(a.dwSliderCtor);
		CCtrlSlider__SetRange = reinterpret_cast<void(__thiscall*)(void* ecx, int range)>(a.dwSliderSetRange);
		CCtrlSlider__SetPos = reinterpret_cast<void(__thiscall*)(void* ecx, int pos)>(a.dwSliderSetPos);
		CheckRef__Assign = reinterpret_cast<void*(__thiscall*)(void* ecx, void* pCheck)>(a.dwCheckAssign);
		CheckRef__Release = reinterpret_cast<void(__thiscall*)(void* ecx)>(a.dwCheckRelease);
		CheckParam__ctor = reinterpret_cast<void*(__thiscall*)(void* ecx)>(a.dwCheckParamCtor);
		CheckParam__dtor = reinterpret_cast<void(__thiscall*)(void* ecx)>(a.dwCheckParamDtor);
		CCtrlCheckBox__ctor = reinterpret_cast<void*(__thiscall*)(void* ecx)>(a.dwCheckCtor);
		CCtrlCheckBox__SetChecked = reinterpret_cast<void(__thiscall*)(void* ecx, int bChecked)>(a.dwCheckSetChecked);
		CWnd__GetCanvas = reinterpret_cast<IUnknown**(__thiscall*)(void* ecx, IUnknown** result)>(a.dwGetCanvas);
		CWnd__InvalidateRect = reinterpret_cast<void(__thiscall*)(void* ecx, const RECT* pRect)>(a.dwInvalidateRect);
		CWnd__CreateWnd = reinterpret_cast<void(__thiscall*)(void* ecx, int x, int y, int w, int h, int z, int bScreenCoord, void* pData, int bSetFocus)>(a.dwCreateWnd);
		IWzCanvas__get_width = reinterpret_cast<int(__thiscall*)(void* ecx)>(a.dwCanvasGetWidth);
		IWzCanvas__get_height = reinterpret_cast<int(__thiscall*)(void* ecx)>(a.dwCanvasGetHeight);
		const ULONG_PTR uCreateDlg = a.dwCreateDlgCall + 5 + *(const DWORD*)(pCall + 1);
		SADDR(&_CDialog__CreateDlg, uCreateDlg);
		SADDR(&_CDialog__CreateDlg121, uCreateDlg);
		SADDR(&_CUISysOpt__OnCreate, a.dwOnCreate);
		SADDR(&_CUISysOpt__OnChildNotify, a.dwOnChildNotify);
		SADDR(&_CUISysOpt__SetRet, a.dwSetRet);
		SADDR(&_CUISysOpt__dtor, a.dwDtor);
		void* pCreateDlgHook = bIs121 ? (void*)CUISysOpt__CreateDlg_Hook121 : (void*)CUISysOpt__CreateDlg_Hook;
		bool bResult = true;
		auto Hook = [&bResult](auto** ppFunc, void* pDetour, const wchar_t* name) {
			const bool bOk = SHOOK(true, ppFunc, pDetour) != FALSE;
			if (!bOk) {
				DEBUG(std::wstring(L"SysOpt: SHOOK failed ") + name);
			}
			bResult = bResult && bOk;
		};
		Hook(&_CUISysOpt__OnCreate, CUISysOpt__OnCreate_Hook, L"OnCreate");
		Hook(&_CUISysOpt__OnChildNotify, CUISysOpt__OnChildNotify_Hook, L"OnChildNotify");
		Hook(&_CUISysOpt__SetRet, CUISysOpt__SetRet_Hook, L"SetRet");
		Hook(&_CUISysOpt__dtor, CUISysOpt__dtor_Hook, L"dtor");
		bResult = bResult && WriteCodeInt(a.dwCreateDlgCall + 1, (DWORD)pCreateDlgHook - (a.dwCreateDlgCall + 5));
		DEBUG(L"SysOpt: hooked=" + std::to_wstring(bResult));
		return bResult;
	}

	bool HookSkillEffect() {
		bSkillEffect = HookDraw() && SkillEffect::Hook();
		return bSkillEffect;
	}

	bool HookDamageNumber() {
		bDamageNumber = HookDraw() && DamageNumber::AddOptions();
		return bDamageNumber;
	}
}
