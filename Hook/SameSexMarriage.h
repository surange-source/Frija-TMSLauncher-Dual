#pragma once

// Characters of the same gender can get engaged, and so can a woman propose
namespace SameSexMarriage {
	// Only checks the client, nothing is changed until Enable. Hook.ini decides
	bool Hook();
	bool Enable(bool bEnable);
}
