#include "pch.h"
#include "BuffTime.h"
#include "com/com.h"
#include "Resources/ClientVersion.h"

#include <map>

namespace {
	const int kMaxSeconds = 60;

	// CTemporaryStatView::TEMPORARY_STAT, one icon. The id offset is the same in both versions;
	// the layer, noShadow and the time left moved by one field in TMS121 (sToolTip inserted at +0x28)
	const size_t kIdOffset = 0x20;
	const DWORD kBattleship = 5221006; // Its icon counts the durability of the ship

	const int kIconSize = 32;
	const int kLayerZ = 0xC006156D; // The icon and the shadow on it are at 0xC006156C

	// Black pixels around every yellow one. The highest of the kDigitWidth bits is the left pixel
	const DWORD kDigitColor = 0xFFFFE632;
	const DWORD kOutlineColor = 0xFF000000;
	const int kDigitWidth = 7;
	const int kDigitHeight = 10;
	const int kDigitSpace = 2; // The outlines of two digits touch each other
	const int kOneWidth = 4; // At the right end of its bits
	const BYTE kDigits[10][kDigitHeight] = {
		{ 0x3E, 0x7F, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x7F, 0x3E },
		{ 0x03, 0x07, 0x0F, 0x0F, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03 },
		{ 0x3E, 0x7F, 0x63, 0x03, 0x07, 0x0E, 0x1C, 0x38, 0x7F, 0x7F },
		{ 0x3E, 0x7F, 0x63, 0x03, 0x1E, 0x1E, 0x03, 0x63, 0x7F, 0x3E },
		{ 0x06, 0x0E, 0x1E, 0x36, 0x66, 0x66, 0x7F, 0x7F, 0x06, 0x06 },
		{ 0x7F, 0x7F, 0x60, 0x7E, 0x7F, 0x03, 0x03, 0x63, 0x7F, 0x3E },
		{ 0x3E, 0x7F, 0x60, 0x60, 0x7E, 0x7F, 0x63, 0x63, 0x7F, 0x3E },
		{ 0x7F, 0x7F, 0x03, 0x07, 0x06, 0x0E, 0x0C, 0x1C, 0x18, 0x18 },
		{ 0x3E, 0x7F, 0x63, 0x63, 0x3E, 0x3E, 0x63, 0x63, 0x7F, 0x3E },
		{ 0x3E, 0x7F, 0x63, 0x63, 0x7F, 0x3F, 0x03, 0x03, 0x7F, 0x3E },
	};

	// HRESULT (__cdecl *)(const wchar_t *sName, const IID *, void **ppObject, IUnknown *pOuter), PcCreateObject of PCOM.dll, set in Hook()
	typedef HRESULT(__cdecl* CreateObject_t)(const wchar_t* sName, const IID* iid, void** ppObject, IUnknown* pOuter);
	static CreateObject_t gCreateObject = nullptr;

	// The methods of the client's IWzGr2D have other positions than in com/gr2d.h, the ones of the layer are the same
	static void** gGr2DSlot = nullptr;

	struct BuffAddresses {
		DWORD dwCreateObject;
		DWORD dwGr2D;
		size_t nCreateLayerIndex;
		size_t nNoShadowOffset; // info/noShadow of an item, its icon doesn't show the time either
		size_t nTimeLeftOffset; // Milliseconds, 30 less at every update
		DWORD dwSetLeft;
		DWORD dwDestructor;
		DWORD dwHide;
		DWORD dwShow;
		size_t nLayerOffset; // The layer of the icon
	};
	const BuffAddresses kBuff113 = {
		0x00BF5ED0, 0x00BF66FC, 0x60 / sizeof(void*), 0x34, 0x38, 0x007B832B, 0x007B7FB1, 0x007B6546, 0x007B63C5, 0x28,
	};
	const BuffAddresses kBuff121 = {
		0x00DA9E10, 0x00DAAA78, 0x64 / sizeof(void*), 0x38, 0x3C, 0x00895B5A, 0x008957E0, 0x00893CEB, 0x00893B6A, 0x2C,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const BuffAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kBuff121 : kBuff113;
	}
	typedef HRESULT(__stdcall* CreateLayer_t)(void* pThis, int x, int y, UINT width, UINT height, int z, VARIANT vCanvas, VARIANT vFilter, IWzGr2DLayer** ppLayer);

	// Every number is drawn once and kept for the whole session, 4 KB each.
	// Never released, because the client's COM DLLs are unloaded before this one at exit
	static IWzCanvas* numbers[kMaxSeconds + 1] = {};

	struct Timer {
		IWzGr2DLayer* pLayer;
		int nSeconds;
	};
	// By icon. Never freed, because the client may still remove icons while this dll is unloaded
	static std::map<void*, Timer>& timers = *new std::map<void*, Timer>();
	static bool bHidden = false; // In the cash shop and the auction

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	_variant_t Missing() {
		return _variant_t((long)DISP_E_PARAMNOTFOUND, VT_ERROR);
	}

#pragma region Number
	int GetDigitWidth(int nDigit) {
		return nDigit == 1 ? kOneWidth : kDigitWidth;
	}

	// A new canvas still has the old content of its memory, and DrawRectangle can't make a pixel transparent
	bool Clear(IWzCanvas* pCanvas) {
		IWzRawCanvasPtr pRaw;
		int nPitch = 0;
		VARIANT address;
		VariantInit(&address);
		const HRESULT hrRaw = pCanvas->get_rawCanvas(0, 0, &pRaw);
		const HRESULT hrLock = SUCCEEDED(hrRaw) && pRaw != nullptr ? pRaw->raw__LockAddress(&nPitch, &address) : hrRaw;
		if (FAILED(hrLock) || pRaw == nullptr) {
			DEBUG(L"BuffTime clear raw=" + std::to_wstring((long)hrRaw) + L" lock=" + std::to_wstring((long)hrLock));
			return false;
		}
		const bool bLocked = (address.vt & VT_BYREF) != 0 && address.byref != nullptr;
		for (int y = 0; bLocked && y < kIconSize; y++) {
			memset((BYTE*)address.byref + y * nPitch, 0, kIconSize * sizeof(DWORD));
		}
		const HRESULT hrUnlock = pRaw->raw__UnlockAddress(nullptr);
		if (!bLocked || FAILED(hrUnlock)) {
			DEBUG(L"BuffTime clear locked=" + std::to_wstring(bLocked ? 1 : 0) + L" vt=" + std::to_wstring((long)address.vt) +
				L" pitch=" + std::to_wstring(nPitch) + L" unlock=" + std::to_wstring((long)hrUnlock));
		}
		return SUCCEEDED(hrUnlock) && bLocked;
	}

	bool DrawDigit(IWzCanvas* pCanvas, int nDigit, int x, int y, DWORD dwColor) {
		const int nWidth = GetDigitWidth(nDigit);
		for (int row = 0; row < kDigitHeight; row++) {
			for (int left = 0; left < nWidth; left++) {
				int right = left;
				while (right < nWidth && (kDigits[nDigit][row] & (1 << (nWidth - 1 - right)))) {
					right++;
				}
				if (right > left) {
					if (FAILED(pCanvas->raw_DrawRectangle(x + left, y + row, right - left, 1, dwColor))) {
						return false;
					}
					left = right;
				}
			}
		}
		return true;
	}

	bool DrawNumber(IWzCanvas* pCanvas, int nNumber) {
		const int digits[] = { nNumber / 10, nNumber % 10 };
		const int nFirst = nNumber >= 10 ? 0 : 1;
		const int nWidth = GetDigitWidth(digits[1]) + (nFirst == 0 ? GetDigitWidth(digits[0]) + kDigitSpace : 0);
		const int y = (kIconSize - kDigitHeight) / 2;
		// All outlines first, so that none of them covers the digit next to it
		for (bool bOutline : { true, false }) {
			int x = (kIconSize - nWidth) / 2;
			for (int i = nFirst; i < 2; i++) {
				const int nBorder = bOutline ? 1 : 0;
				for (int dy = -nBorder; dy <= nBorder; dy++) {
					for (int dx = -nBorder; dx <= nBorder; dx++) {
						if (!DrawDigit(pCanvas, digits[i], x + dx, y + dy, bOutline ? kOutlineColor : kDigitColor)) {
							return false;
						}
					}
				}
				x += GetDigitWidth(digits[i]) + kDigitSpace;
			}
		}
		return true;
	}

	IWzCanvas* GetNumber(int nNumber) {
		IWzCanvas*& pNumber = numbers[nNumber];
		if (pNumber == nullptr && gCreateObject == nullptr) {
			// The pointer is only filled when PCOM initializes, which can be after Hook() already ran;
			// DamageSkin reads the global on every use for the same reason
			gCreateObject = *reinterpret_cast<CreateObject_t*>(Addresses().dwCreateObject);
		}
		if (pNumber == nullptr && gCreateObject != nullptr) {
			IWzCanvasPtr pCanvas;
			const HRESULT hrObject = gCreateObject(L"Canvas", &__uuidof(IWzCanvas), (void**)&pCanvas, nullptr);
			bool bOk = SUCCEEDED(hrObject) && pCanvas != nullptr;
			HRESULT hrCreate = hrObject;
			if (bOk) {
				hrCreate = pCanvas->raw_Create(kIconSize, kIconSize, Missing(), _variant_t((long)CP_A8R8G8B8));
				bOk = SUCCEEDED(hrCreate);
			}
			const bool bClear = bOk && Clear(pCanvas);
			const bool bDraw = bClear && DrawNumber(pCanvas, nNumber);
			if (bDraw) {
				pNumber = pCanvas.Detach();
			}
			else {
				DEBUG(L"BuffTime canvas num=" + std::to_wstring(nNumber) + L" object=" + std::to_wstring((long)hrObject) +
					L" create=" + std::to_wstring((long)hrCreate) + L" clear=" + std::to_wstring(bClear ? 1 : 0) + L" draw=" + std::to_wstring(bDraw ? 1 : 0));
			}
		}
		else if (pNumber == nullptr) {
			DEBUG(L"BuffTime canvas num=" + std::to_wstring(nNumber) + L" object=null");
		}
		return pNumber;
	}
#pragma endregion

#pragma region Layer
	// It hangs on the icon, so it moves with it and is enlarged with it at 2K and 4K
	IWzGr2DLayer* CreateLayer(IWzGr2DLayer* pIconLayer) {
		if (gGr2DSlot == nullptr || *gGr2DSlot == nullptr) {
			return nullptr;
		}
		void* pGr2D = *gGr2DSlot;
		const CreateLayer_t create = (*reinterpret_cast<CreateLayer_t**>(pGr2D))[Addresses().nCreateLayerIndex];
		IWzGr2DLayerPtr pLayer;
		if (FAILED(create(pGr2D, 0, 0, 0, 0, 0, _variant_t(0L), Missing(), &pLayer)) || pLayer == nullptr ||
			FAILED(pLayer->put_z(kLayerZ)) || FAILED(pLayer->put_color(0xFFFFFFFF)) ||
			FAILED(pLayer->put_origin(_variant_t((IUnknown*)pIconLayer)))) {
			return nullptr;
		}
		return pLayer.Detach();
	}

	bool ShowNumber(IWzGr2DLayer* pLayer, IWzGr2DLayer* pIconLayer, int nNumber, bool bReplace) {
		IWzCanvas* pCanvas = GetNumber(nNumber);
		if (pCanvas == nullptr) {
			return false;
		}
		if (bReplace) {
			IWzCanvasPtr pOld;
			pLayer->raw_RemoveCanvas(_variant_t(-2L), &pOld); // All of them, the same as the client does for the shadow
		}
		// The client centers an icon of another size in its place
		int nWidth = kIconSize;
		int nHeight = kIconSize;
		pIconLayer->get_width(&nWidth);
		pIconLayer->get_height(&nHeight);
		_variant_t result;
		const HRESULT hrInsert = pLayer->raw_InsertCanvas(pCanvas, _variant_t(1000L), _variant_t(255L), _variant_t(255L), Missing(), Missing(), &result);
		const HRESULT hrMove = SUCCEEDED(hrInsert) ? pLayer->raw_RelMove(-(kIconSize - nWidth) / 2, -(kIconSize - nHeight) / 2, Missing(), Missing()) : hrInsert;
		if (FAILED(hrInsert) || FAILED(hrMove)) {
			DEBUG(L"BuffTime show num=" + std::to_wstring(nNumber) + L" insert=" + std::to_wstring((long)hrInsert) + L" move=" + std::to_wstring((long)hrMove));
		}
		return SUCCEEDED(hrInsert) && SUCCEEDED(hrMove);
	}

	void ReleaseLayer(Timer& timer) {
		if (timer.pLayer != nullptr) {
			timer.pLayer->Release();
			timer.pLayer = nullptr;
		}
	}

	void Remove(void* pIcon) {
		const auto it = timers.find(pIcon);
		if (it != timers.end()) {
			ReleaseLayer(it->second);
			timers.erase(it);
		}
	}

	// 0 if there is nothing to show
	int GetSeconds(void* pIcon) {
		const int tLeft = Field<int>(pIcon, Addresses().nTimeLeftOffset);
		if (bHidden || tLeft <= 0 || tLeft > kMaxSeconds * 1000 || Field<int>(pIcon, Addresses().nNoShadowOffset) != 0 ||
			Field<DWORD>(pIcon, kIdOffset) == kBattleship) {
			return 0;
		}
		return (tLeft + 999) / 1000;
	}

	void Update(void* pIcon) {
		const int nSeconds = GetSeconds(pIcon);
		IWzGr2DLayer* pIconLayer = Field<IWzGr2DLayer*>(pIcon, Addresses().nLayerOffset);
		if (nSeconds == 0 || pIconLayer == nullptr) {
			Remove(pIcon);
			return;
		}
		const auto it = timers.find(pIcon);
		if (it != timers.end() && it->second.nSeconds == nSeconds) {
			return;
		}
		const bool bNew = it == timers.end();
		Timer& timer = bNew ? timers[pIcon] : it->second;
		if (bNew) {
			timer.pLayer = CreateLayer(pIconLayer);
		}
		// Also after a failure, so it isn't tried again before the next second
		timer.nSeconds = nSeconds;
		if (timer.pLayer != nullptr && !ShowNumber(timer.pLayer, pIconLayer, nSeconds, !bNew)) {
			DEBUG(L"Unable to show the time of a buff");
			ReleaseLayer(timer);
		}
#if IS_DEBUG_MODE
		else if (timer.pLayer != nullptr) {
			static bool bShownOnce = false;
			if (!bShownOnce) {
				bShownOnce = true;
				DEBUG(L"BuffTime shown seconds=" + std::to_wstring(nSeconds));
			}
		}
#endif
	}
#pragma endregion

	// void __thiscall CTemporaryStatView::TEMPORARY_STAT::SetLeft(TEMPORARY_STAT *this, int tNewLeft)
	// Called at the end of the constructor and at every update
	
	static void(__thiscall* _SetLeft)(void* ecx, int tNewLeft) = nullptr;
	void __fastcall SetLeft_Hook(void* ecx, void* edx, int tNewLeft) {
		_SetLeft(ecx, tNewLeft);
		Update(ecx);
	}

	// void __thiscall CTemporaryStatView::TEMPORARY_STAT::~TEMPORARY_STAT(TEMPORARY_STAT *this)
	
	static void(__thiscall* _Destructor)(void* ecx) = nullptr;
	void __fastcall Destructor_Hook(void* ecx, void* edx) {
		Remove(ecx); // First, it holds a reference to the layer of the icon
		_Destructor(ecx);
	}

	// void __thiscall CTemporaryStatView::Hide(CTemporaryStatView *this). It only makes the icons transparent
	
	static void(__thiscall* _Hide)(void* ecx) = nullptr;
	void __fastcall Hide_Hook(void* ecx, void* edx) {
		bHidden = true;
		for (auto& timer : timers) {
			ReleaseLayer(timer.second);
		}
		timers.clear();
		_Hide(ecx);
	}

	// void __thiscall CTemporaryStatView::Show(CTemporaryStatView *this), on entering a map. The next update adds the numbers
	
	static void(__thiscall* _Show)(void* ecx) = nullptr;
	void __fastcall Show_Hook(void* ecx, void* edx) {
		bHidden = false;
		_Show(ecx);
	}

	// Nothing is changed unless every function is where it should be
	bool CheckClient() {
		const BuffAddresses& a = Addresses();
		struct FunctionCheck {
			DWORD dwAddress;
			BYTE code[13];
		};
		const FunctionCheck functions113[] = {
			{ a.dwSetLeft, { 0xB8, 0x38, 0xEA, 0xAD, 0x00, 0xE8, 0xE7, 0x24, 0x2D, 0x00, 0x83, 0xEC, 0x40 } },
			{ a.dwDestructor, { 0xB8, 0x9A, 0xE9, 0xAD, 0x00, 0xE8, 0x61, 0x28, 0x2D, 0x00, 0x51, 0x56, 0x8B } },
			{ a.dwHide, { 0xB8, 0x24, 0xE6, 0xAD, 0x00, 0xE8, 0xCC, 0x42, 0x2D, 0x00, 0x83, 0xEC, 0x30 } },
			{ a.dwShow, { 0xB8, 0xF8, 0xE5, 0xAD, 0x00, 0xE8, 0x4D, 0x44, 0x2D, 0x00, 0x83, 0xEC, 0x30 } },
		};
		const FunctionCheck functions121[] = {
			{ a.dwSetLeft, { 0xB8, 0x1C, 0xC1, 0xC6, 0x00, 0xE8, 0x98, 0x72, 0x37, 0x00, 0x83, 0xEC, 0x40 } },
			{ a.dwDestructor, { 0xB8, 0x7E, 0xC0, 0xC6, 0x00, 0xE8, 0x12, 0x76, 0x37, 0x00, 0x51, 0x56, 0x8B } },
			{ a.dwHide, { 0xB8, 0x08, 0xBD, 0xC6, 0x00, 0xE8, 0x07, 0x91, 0x37, 0x00, 0x83, 0xEC, 0x30 } },
			{ a.dwShow, { 0xB8, 0xDC, 0xBC, 0xC6, 0x00, 0xE8, 0x88, 0x92, 0x37, 0x00, 0x83, 0xEC, 0x30 } },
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
}

namespace BuffTime {
	bool Hook() {
		const BuffAddresses& a = Addresses();
		gCreateObject = *reinterpret_cast<CreateObject_t*>(a.dwCreateObject);
		gGr2DSlot = reinterpret_cast<void**>(a.dwGr2D);
		if (!CheckClient()) {
			DEBUG(L"Unable to match the buff icons of the client");
			return false;
		}
		SADDR(&_SetLeft, a.dwSetLeft);
		SADDR(&_Destructor, a.dwDestructor);
		SADDR(&_Hide, a.dwHide);
		SADDR(&_Show, a.dwShow);
		// SetLeft last: without the others a layer would stay after its icon
		return SHOOK(true, &_Destructor, Destructor_Hook) &&
			SHOOK(true, &_Hide, Hide_Hook) &&
			SHOOK(true, &_Show, Show_Hook) &&
			SHOOK(true, &_SetLeft, SetLeft_Hook);
	}
}
