#pragma once

#include <RetroGBm/IDisplayOutput.h>
#include "Render/RenderTexture.h"

#include <cstdint>
#include <mutex>
#include <vector>

class DisplayOutput : public IDisplayOutput
{
	Render::RenderTexture* m_RenderTexture = nullptr;

public:
	DisplayOutput(Render::RenderTexture* render_texture);
	virtual ~DisplayOutput() = default;

	void Draw(void* pixel_buffer, int width, int height) override;

	// The last frame drawn. The pixels are a copy, as the emulator that drew them can be gone by now.
	// They last until the next call
	struct Frame
	{
		void* pixels = nullptr;
		int width = 160;
		int height = 144;
	};

	Frame GetFrame();

private:
	// Set by the emulator thread
	std::mutex m_Mutex;
	std::vector<uint32_t> m_Drawn;
	int m_Width = 0;
	int m_Height = 0;

	// Read by the UI thread
	std::vector<uint32_t> m_Shown;
};