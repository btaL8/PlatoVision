// replay_predict <in.csv> <out.csv> [--advice]: PlatoVision --predict-strokes without the program around it
// (StrokePredictions.h).
#include "StrokePredictions.h"

#include <string_view>

int main(int argc, char** argv)
{
    return argc < 3 ? 2 : predictStrokes(argv[1], argv[2], argc > 3 && std::string_view(argv[3]) == "--advice");
}
