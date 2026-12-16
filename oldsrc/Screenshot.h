#pragma once

#include <string>

struct AppContext;

// Remembers a screenshot request; the capture happens at the end of the frame so the image
// holds everything drawn, console and overlays included. An empty name picks shotNNNN.
void Screenshot_Request(const std::string& name);

// Call after all drawing and before Present. Copies the back buffer to a staging texture and
// writes screenshots/<name>.bmp (24-bit, uncompressed) if a screenshot was requested.
void Screenshot_CaptureIfRequested(AppContext& app);

// Call when leaving the frame loop: logs a request that never got a frame to capture
void Screenshot_Shutdown();
