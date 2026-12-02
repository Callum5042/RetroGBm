#include "Render/DisplayOutput.h"

DisplayOutput::DisplayOutput(Render::RenderTexture* render_texture) : m_RenderTexture(render_texture)
{
}

void DisplayOutput::Draw(void* pixel_buffer, int width, int height)
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	m_Frame = { pixel_buffer, width, height };
}

DisplayOutput::Frame DisplayOutput::GetFrame()
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	return m_Frame;
}