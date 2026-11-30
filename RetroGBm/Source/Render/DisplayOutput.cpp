#include "Render/DisplayOutput.h"

DisplayOutput::DisplayOutput(Render::RenderTexture* render_texture) : m_RenderTexture(render_texture)
{
}

void DisplayOutput::Draw(void* pixel_buffer, int width, int height)
{
	PixelBuffer = pixel_buffer;
	Width = width;
	Height = height;
}