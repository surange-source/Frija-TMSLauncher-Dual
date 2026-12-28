#pragma once

// Characters can wear the cash equipment of the other gender
namespace CashGender {
	// The calls are redirected at startup and give the original answers until Enable. Hook.ini decides
	bool Hook();
	void Enable(bool bEnable);
}
