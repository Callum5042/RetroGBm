#pragma once

#include <RetroGBm/IDisplayOutput.h>
#include "Render/RenderTexture.h"

#include <mutex>
#include <vector>

class DisplayOutput : public IDisplayOutput
{
	Render::RenderTexture* m_RenderTexture = nullptr;

public:
	DisplayOutput(Render::RenderTexture* render_texture);
	virtual ~DisplayOutput() = default;

	void Draw(void* pixel_buffer, int width, int height) override;

	// The last frame drawn. The emulator thread sets it, so the buffer and its size are read together.
	struct Frame
	{
		void* pixels = nullptr;
		int width = 160;
		int height = 144;
	};

	Frame GetFrame();

private:
	std::mutex m_Mutex;
	Frame m_Frame;
};