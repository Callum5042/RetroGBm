#include "Render/DisplayOutput.h"

DisplayOutput::DisplayOutput(Render::RenderTexture* render_texture) : m_RenderTexture(render_texture)
{
}

void DisplayOutput::Draw(void* pixel_buffer, int width, int height)
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	const uint32_t* pixels = static_cast<const uint32_t*>(pixel_buffer);
	m_Drawn.assign(pixels, pixels + width * height);
	m_Width = width;
	m_Height = height;
}

DisplayOutput::Frame DisplayOutput::GetFrame()
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	if (m_Drawn.empty())
	{
		return {};
	}

	m_Shown = m_Drawn;
	return { m_Shown.data(), m_Width, m_Height };
}