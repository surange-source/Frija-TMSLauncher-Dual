#pragma once

// Screen resolution chosen in the system option window
namespace Resolution {
	bool Hook();
	// Whether Hook() succeeded; without it the combo box would do nothing
	bool IsHooked();

	int GetCount();
	const char* GetName(int index);
	// The chosen resolution. Login, cash shop and auction are always 800x600
	int GetIndex();
	// The resolution in use
	int GetWidth();
	int GetHeight();
	// A pixel of the status bar is this many pixels of the screen
	int GetScale();
	// The screen size divided by the scale. Scaled layers and windows have their position in it
	int GetUiWidth();
	int GetUiHeight();
	// The screen in the coordinates of a normal window
	int GetWindowAreaWidth();
	int GetWindowAreaHeight();

	// Takes effect at the next frame
	void Select(int index);
	// Keeps the chosen resolution for the next start
	void Save();
}
