#pragma once

class IDisplayOutput
{
public:
	IDisplayOutput() = default;
	virtual ~IDisplayOutput() = default;

	// Called once a frame with the screen: width x height pixels (0xAABBGGRR), rows packed with no padding.
	// Usually 160x144, or 256x224 with a Super Game Boy border.
	virtual void Draw(void* pixel_buffer, int width, int height) = 0;
};