// Run a recorded game through the live analysis and calibration recorder.
//
//   replay_video <recording.mp4> <output directory> [--show]
//
// Same as PlatoVision --replay. Shot files go to <output directory>/sessions.
// --show displays the analysis while it runs (Esc stops).

#include "VideoReplay.h"

#include <cstring>
#include <iostream>

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "usage: replay_video <recording.mp4> <output directory> [--show]\n";
        return 2;
    }
    const bool show = argc > 3 && std::strcmp(argv[3], "--show") == 0;
    return replayRecording(argv[1], argv[2], show);
}
