#pragma once

namespace ClientVersion {
	// The client version the fixed-address features are written for. Detected by
	// comparing the entry bytes of one function of each version, because the
	// version in the first packet is only known after connecting
	enum class Id {
		Unknown,
		V113,
		V121,
	};

	bool Init();
	Id Get();
}
